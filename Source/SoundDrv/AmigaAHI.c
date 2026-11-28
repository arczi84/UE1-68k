/*=============================================================================
	AmigaAHI.c: native AHI audio backend for the Amiga SoundDrv.

	Replaces SDL 1.2 audio + SDL_mixer. AHI's own mixer plays the effect
	channels (volume, panning and per-channel frequency, so pitch is free).
	The last channel streams music: two AHIST_DYNAMICSAMPLE buffers are
	double-buffered from the SoundFunc hook (the pattern of the AHI SDK's
	DoubleBuffer.c example), refilled from a ring that the game task fills
	with libmodplug output.
=============================================================================*/

#include <exec/exec.h>
#include <exec/memory.h>
#include <devices/ahi.h>
#include <utility/hooks.h>
#include <proto/exec.h>
#include <proto/ahi.h>
#include <string.h>

#include "AmigaAHI.h"

extern unsigned int AmigaTicksMs( void );

#define AHI_MAX_SOUNDS   1024
#define AHI_MUSIC_SOUND0 0
#define AHI_MUSIC_SOUND1 1
#define AHI_FIRST_SFX_SOUND 2
#define AHI_MAX_CHANNELS 64
#define AHI_RING_BYTES   131072

struct Library* AHIBase = NULL;

struct AmigaAHISample
{
	UWORD Id;
	ULONG Frames;
	ULONG Rate;
	ULONG Bytes;
	APTR  Memory;
};

struct AmigaAHIChannel
{
	AmigaAHISample* Sample;
	int   Loop;
	ULONG EndTick;
	int   Active;
};

static struct MsgPort*      GPort = NULL;
static struct AHIRequest*   GRequest = NULL;
static int                  GDeviceOpen = 0;
static struct AHIAudioCtrl* GCtrl = NULL;
static APTR                 GPool = NULL;
static int                  GChannels = 0;      /* effect channels */
static int                  GMusicChannel = 0;
static ULONG                GMixRate = 0;
static int                  GMasterVolumeSet = 0;
static const char*          GError = "";

static UWORD GFreeIds[AHI_MAX_SOUNDS];
static int   GFreeIdCount = 0;
static struct AmigaAHIChannel GChannel[AHI_MAX_CHANNELS];

/* Music stream. */
static struct AHISampleInfo GMusicInfo[2];
static APTR          GMusicBuffer[2] = { NULL, NULL };
static ULONG         GMusicBufferBytes = 0;
static UBYTE         GRing[AHI_RING_BYTES];
static volatile ULONG GRingRead = 0;
static volatile ULONG GRingWrite = 0;
static volatile int   GMusicRunning = 0;
static volatile int   GMusicCurrent = -1;
static volatile int   GMusicBlocks = 0;
static ULONG          GMusicRate = 0;
static volatile int   GMusicUnderruns = 0;
/* Diagnostic: tick of the first underruns (written from the SoundFunc). */
#define AHI_UNDERRUN_LOG 8
static volatile ULONG GUnderrunTick[AHI_UNDERRUN_LOG];

static struct Hook GSoundHook;

/*-----------------------------------------------------------------------------
	Music ring (single producer: game task, single consumer: SoundFunc).
-----------------------------------------------------------------------------*/

static ULONG RingQueued( void )
{
	return ( GRingWrite - GRingRead ) & ( AHI_RING_BYTES - 1 );
}

static void RingRead( UBYTE* Dest, ULONG Bytes )
{
	ULONG Have = RingQueued();
	ULONG Read = GRingRead;
	ULONG Take = Have < Bytes ? Have : Bytes;
	ULONG First = AHI_RING_BYTES - Read;
	if( First > Take )
		First = Take;
	memcpy( Dest, GRing + Read, First );
	if( Take > First )
		memcpy( Dest + First, GRing, Take - First );
	GRingRead = ( Read + Take ) & ( AHI_RING_BYTES - 1 );
	if( Take < Bytes )
	{
		memset( Dest + Take, 0, Bytes - Take );
		if( GMusicRunning )
		{
			if( GMusicUnderruns < AHI_UNDERRUN_LOG )
				GUnderrunTick[GMusicUnderruns] = AmigaTicksMs();
			++GMusicUnderruns;
		}
	}
}

/* Called by AHI each time a sound has been started on a channel, possibly
   from an interrupt. AHISF_IMM must not be used here. */
static ULONG AmigaAHISoundFunc(
	struct Hook* Hook __asm("a0"),
	struct AHIAudioCtrl* Ctrl __asm("a2"),
	struct AHISoundMessage* Msg __asm("a1") )
{
	int Next;
	(void)Hook;
	if( Msg->ahism_Channel != GMusicChannel || !GMusicRunning )
		return 0;
	GMusicCurrent = GMusicCurrent < 0 ? 0 : ( GMusicCurrent ^ 1 );
	Next = GMusicCurrent ^ 1;
	RingRead( (UBYTE*)GMusicBuffer[Next], GMusicBufferBytes );
	AHI_SetSound( GMusicChannel, AHI_MUSIC_SOUND0 + Next, 0, 0, Ctrl, AHISF_NONE );
	++GMusicBlocks;
	return 0;
}

/*-----------------------------------------------------------------------------
	Open / close.
-----------------------------------------------------------------------------*/

const char* AmigaAHIError( void )
{
	return GError;
}

static void AmigaAHIFreeAll( void )
{
	if( GCtrl )
	{
		AHI_ControlAudio( GCtrl, AHIC_Play, FALSE, TAG_DONE );
		if( GMasterVolumeSet )
		{
			struct AHIEffMasterVolume Cancel;
			Cancel.ahie_Effect = AHIET_CANCEL | AHIET_MASTERVOLUME;
			Cancel.ahiemv_Volume = 0x10000;
			AHI_SetEffect( &Cancel, GCtrl );
			GMasterVolumeSet = 0;
		}
		/* Also unloads every sound. */
		AHI_FreeAudio( GCtrl );
		GCtrl = NULL;
	}
	GMusicRunning = 0;
	if( GPool )
	{
		DeletePool( GPool );
		GPool = NULL;
	}
	GMusicBuffer[0] = GMusicBuffer[1] = NULL;
	if( GDeviceOpen )
	{
		CloseDevice( (struct IORequest*)GRequest );
		GDeviceOpen = 0;
	}
	AHIBase = NULL;
	if( GRequest )
	{
		DeleteIORequest( (struct IORequest*)GRequest );
		GRequest = NULL;
	}
	if( GPort )
	{
		DeleteMsgPort( GPort );
		GPort = NULL;
	}
	memset( GChannel, 0, sizeof(GChannel) );
	GFreeIdCount = 0;
}

int AmigaAHIOpen( int Rate, int Channels, int* ActualRate )
{
	ULONG MaxPlaySamples = 0;
	ULONG Frames;
	int i;

	if( GCtrl )
		return 0;
	if( Channels < 1 )
		Channels = 1;
	if( Channels > AHI_MAX_CHANNELS - 1 )
		Channels = AHI_MAX_CHANNELS - 1;

	if( !(GPort = CreateMsgPort()) ||
		!(GRequest = (struct AHIRequest*)CreateIORequest( GPort, sizeof(struct AHIRequest) )) )
	{
		GError = "no memory for the AHI request";
		AmigaAHIFreeAll();
		return -1;
	}
	GRequest->ahir_Version = 4;
	if( OpenDevice( (STRPTR)AHINAME, AHI_NO_UNIT, (struct IORequest*)GRequest, 0 ) != 0 )
	{
		GError = "cannot open ahi.device v4";
		AmigaAHIFreeAll();
		return -1;
	}
	GDeviceOpen = 1;
	AHIBase = (struct Library*)GRequest->ahir_Std.io_Device;

	GSoundHook.h_Entry = (HOOKFUNC)AmigaAHISoundFunc;
	GSoundHook.h_SubEntry = NULL;
	GSoundHook.h_Data = NULL;

	GChannels = Channels;
	GMusicChannel = Channels;
	GCtrl = AHI_AllocAudio(
		AHIA_AudioID, AHI_DEFAULT_ID,
		AHIA_MixFreq, (ULONG)Rate,
		AHIA_Channels, (ULONG)( Channels + 1 ),
		AHIA_Sounds, (ULONG)AHI_MAX_SOUNDS,
		AHIA_SoundFunc, (ULONG)&GSoundHook,
		TAG_DONE );
	if( !GCtrl )
	{
		GError = "AHI_AllocAudio failed (audio hardware busy or no default mode)";
		AmigaAHIFreeAll();
		return -1;
	}

	GMixRate = (ULONG)Rate;
	AHI_ControlAudio( GCtrl, AHIC_MixFreq_Query, (ULONG)&GMixRate, TAG_DONE );
	AHI_GetAudioAttrs( AHI_INVALID_ID, GCtrl, AHIDB_MaxPlaySamples, (ULONG)&MaxPlaySamples, TAG_DONE );

	if( !(GPool = CreatePool( MEMF_PUBLIC, 65536, 16384 )) )
	{
		GError = "no memory for the sample pool";
		AmigaAHIFreeAll();
		return -1;
	}

	/* Music buffers at the mixing rate: at least AHIDB_MaxPlaySamples
	   frames (AHI requirement for dynamic samples), ~46 ms minimum. */
	Frames = MaxPlaySamples;
	if( Frames < 1024 )
		Frames = 1024;
	/* The music may be decoded below the mixing rate (AHI resamples it):
	   size for the mixing rate, which is the worst case. */
	GMusicBufferBytes = Frames * 4;
	for( i = 0; i < 2; ++i )
	{
		GMusicBuffer[i] = AllocPooled( GPool, GMusicBufferBytes );
		if( !GMusicBuffer[i] )
		{
			GError = "no memory for the music buffers";
			AmigaAHIFreeAll();
			return -1;
		}
		memset( GMusicBuffer[i], 0, GMusicBufferBytes );
		GMusicInfo[i].ahisi_Type = AHIST_S16S;
		GMusicInfo[i].ahisi_Address = GMusicBuffer[i];
		GMusicInfo[i].ahisi_Length = Frames;
		if( AHI_LoadSound( AHI_MUSIC_SOUND0 + i, AHIST_DYNAMICSAMPLE, &GMusicInfo[i], GCtrl ) != AHIE_OK )
		{
			GError = "AHI_LoadSound failed for the music buffers";
			AmigaAHIFreeAll();
			return -1;
		}
	}

	GFreeIdCount = 0;
	for( i = AHI_MAX_SOUNDS - 1; i >= AHI_FIRST_SFX_SOUND; --i )
		GFreeIds[GFreeIdCount++] = (UWORD)i;
	memset( GChannel, 0, sizeof(GChannel) );

	if( AHI_ControlAudio( GCtrl, AHIC_Play, TRUE, TAG_DONE ) != AHIE_OK )
	{
		GError = "AHI_ControlAudio(AHIC_Play) failed";
		AmigaAHIFreeAll();
		return -1;
	}

	/* AHI scales the mix by 1/channels. Give every channel unity gain, like
	   SDL_mixer's saturating sum did (top of the documented range). */
	{
		struct AHIEffMasterVolume Master;
		Master.ahie_Effect = AHIET_MASTERVOLUME;
		Master.ahiemv_Volume = (Fixed)( ( Channels + 1 ) << 16 );
		GMasterVolumeSet = AHI_SetEffect( &Master, GCtrl ) == AHIE_OK;
	}

	if( ActualRate )
		*ActualRate = (int)GMixRate;
	return 0;
}

void AmigaAHIClose( void )
{
	AmigaAHIFreeAll();
}

void AmigaAHIEmergencyShutdown( void )
{
	AmigaAHIFreeAll();
}

/*-----------------------------------------------------------------------------
	Samples.
-----------------------------------------------------------------------------*/

static ULONG ReadLE32( const UBYTE* P )
{
	return (ULONG)P[0] | ((ULONG)P[1] << 8) | ((ULONG)P[2] << 16) | ((ULONG)P[3] << 24);
}

static UWORD ReadLE16( const UBYTE* P )
{
	return (UWORD)( P[0] | ( P[1] << 8 ) );
}

AmigaAHISample* AmigaAHILoadWave( const void* Data, int Length )
{
	const UBYTE* File = (const UBYTE*)Data;
	const UBYTE* Pcm = NULL;
	ULONG PcmBytes = 0, Rate = 0, Pos = 12, Frames, i;
	UWORD Format = 0, NumChannels = 0, Bits = 0;
	struct AHISampleInfo Info;
	AmigaAHISample* Sample;
	ULONG Bytes;

	GError = "";
	if( !GCtrl )
	{
		GError = "audio not open";
		return NULL;
	}
	if( Length < 12 || memcmp( File, "RIFF", 4 ) || memcmp( File + 8, "WAVE", 4 ) )
	{
		GError = "not a RIFF/WAVE file";
		return NULL;
	}
	while( Pos + 8 <= (ULONG)Length )
	{
		ULONG Size = ReadLE32( File + Pos + 4 );
		const UBYTE* Body = File + Pos + 8;
		ULONG Avail = (ULONG)Length - ( Pos + 8 );
		if( Size > Avail )
			Size = Avail;
		if( !memcmp( File + Pos, "fmt ", 4 ) && Size >= 16 )
		{
			Format = ReadLE16( Body );
			NumChannels = ReadLE16( Body + 2 );
			Rate = ReadLE32( Body + 4 );
			Bits = ReadLE16( Body + 14 );
		}
		else if( !memcmp( File + Pos, "data", 4 ) )
		{
			Pcm = Body;
			PcmBytes = Size;
		}
		Pos += 8 + ( ( Size + 1 ) & ~1UL );
	}
	if( Format != 1 || !Pcm || !Rate || ( NumChannels != 1 && NumChannels != 2 ) || ( Bits != 8 && Bits != 16 ) )
	{
		GError = "unsupported WAVE format (PCM 8/16 bit mono/stereo only)";
		return NULL;
	}
	Frames = PcmBytes / ( NumChannels * ( Bits / 8 ) );
	if( !Frames )
	{
		GError = "empty WAVE data";
		return NULL;
	}
	if( !GFreeIdCount )
	{
		GError = "out of AHI sound slots";
		return NULL;
	}
	Bytes = Frames * NumChannels * ( Bits / 8 );
	Sample = (AmigaAHISample*)AllocPooled( GPool, sizeof(AmigaAHISample) );
	if( !Sample )
	{
		GError = "out of memory";
		return NULL;
	}
	Sample->Memory = AllocPooled( GPool, Bytes );
	if( !Sample->Memory )
	{
		FreePooled( GPool, Sample, sizeof(AmigaAHISample) );
		GError = "out of memory";
		return NULL;
	}
	/* AHI wants signed 8 bit and big-endian 16 bit. */
	if( Bits == 8 )
	{
		UBYTE* Dest = (UBYTE*)Sample->Memory;
		for( i = 0; i < Bytes; ++i )
			Dest[i] = (UBYTE)( Pcm[i] ^ 0x80 );
		Info.ahisi_Type = NumChannels == 2 ? AHIST_S8S : AHIST_M8S;
	}
	else
	{
		UBYTE* Dest = (UBYTE*)Sample->Memory;
		for( i = 0; i < Bytes; i += 2 )
		{
			Dest[i] = Pcm[i + 1];
			Dest[i + 1] = Pcm[i];
		}
		Info.ahisi_Type = NumChannels == 2 ? AHIST_S16S : AHIST_M16S;
	}
	Info.ahisi_Address = Sample->Memory;
	Info.ahisi_Length = Frames;
	Sample->Id = GFreeIds[GFreeIdCount - 1];
	Sample->Frames = Frames;
	Sample->Rate = Rate;
	Sample->Bytes = Bytes;
	if( AHI_LoadSound( Sample->Id, AHIST_SAMPLE, &Info, GCtrl ) != AHIE_OK )
	{
		FreePooled( GPool, Sample->Memory, Bytes );
		FreePooled( GPool, Sample, sizeof(AmigaAHISample) );
		GError = "AHI_LoadSound failed";
		return NULL;
	}
	--GFreeIdCount;
	return Sample;
}

void AmigaAHIFreeSample( AmigaAHISample* Sample )
{
	int i;
	if( !Sample || !GCtrl )
		return;
	for( i = 0; i < GChannels; ++i )
		if( GChannel[i].Sample == Sample )
			AmigaAHIStop( i );
	AHI_UnloadSound( Sample->Id, GCtrl );
	GFreeIds[GFreeIdCount++] = Sample->Id;
	FreePooled( GPool, Sample->Memory, Sample->Bytes );
	FreePooled( GPool, Sample, sizeof(AmigaAHISample) );
}

/*-----------------------------------------------------------------------------
	Effect channels.
-----------------------------------------------------------------------------*/

int AmigaAHIPlay( int Channel, AmigaAHISample* Sample, int Loop, int Volume, int Pan, float Pitch )
{
	ULONG Freq;
	if( !GCtrl || !Sample || Channel < 0 || Channel >= GChannels )
		return -1;
	if( Pitch <= 0.f )
		Pitch = 1.f;
	Freq = (ULONG)( (float)Sample->Rate * Pitch + 0.5f );
	if( Freq < 100 )
		Freq = 100;
	if( Freq > 192000 )
		Freq = 192000;
	AHI_SetFreq( Channel, Freq, GCtrl, AHISF_IMM );
	AHI_SetVol( Channel, (Fixed)Volume, (sposition)Pan, GCtrl, AHISF_IMM );
	AHI_SetSound( Channel, Sample->Id, 0, 0, GCtrl, AHISF_IMM );
	/* Queue what follows the first pass: the same sound again (loop) or
	   silence (one-shot), replacing anything queued earlier. */
	AHI_SetSound( Channel, Loop ? Sample->Id : AHI_NOSOUND, 0, 0, GCtrl, AHISF_NONE );
	GChannel[Channel].Sample = Sample;
	GChannel[Channel].Loop = Loop;
	GChannel[Channel].Active = 1;
	GChannel[Channel].EndTick = AmigaTicksMs() + (ULONG)( (float)Sample->Frames * 1000.f / (float)Freq ) + 1;
	return 0;
}

void AmigaAHISetVolume( int Channel, int Volume, int Pan )
{
	if( !GCtrl || Channel < 0 || Channel >= GChannels || !GChannel[Channel].Active )
		return;
	AHI_SetVol( Channel, (Fixed)Volume, (sposition)Pan, GCtrl, AHISF_IMM );
}

int AmigaAHIPlaying( int Channel )
{
	struct AmigaAHIChannel* C;
	if( !GCtrl || Channel < 0 || Channel >= GChannels )
		return 0;
	C = &GChannel[Channel];
	if( !C->Active )
		return 0;
	if( C->Loop )
		return 1;
	if( (LONG)( AmigaTicksMs() - C->EndTick ) >= 0 )
	{
		/* Finished: the queued AHI_NOSOUND already silences the channel. */
		C->Active = 0;
		C->Sample = NULL;
		return 0;
	}
	return 1;
}

void AmigaAHIStop( int Channel )
{
	if( !GCtrl || Channel < 0 || Channel >= GChannels )
		return;
	if( AmigaAHIPlaying( Channel ) )
	{
		AHI_SetSound( Channel, AHI_NOSOUND, 0, 0, GCtrl, AHISF_IMM );
		AHI_SetSound( Channel, AHI_NOSOUND, 0, 0, GCtrl, AHISF_NONE );
	}
	GChannel[Channel].Active = 0;
	GChannel[Channel].Sample = NULL;
}

void AmigaAHIStopAll( void )
{
	int i;
	for( i = 0; i < GChannels; ++i )
		AmigaAHIStop( i );
}

/*-----------------------------------------------------------------------------
	Music stream.
-----------------------------------------------------------------------------*/

int AmigaAHIMusicQueued( void )
{
	return (int)RingQueued();
}

int AmigaAHIMusicWrite( const void* Pcm, int Bytes )
{
	ULONG Space = AHI_RING_BYTES - 1 - RingQueued();
	ULONG Write = GRingWrite;
	ULONG Take, First;
	if( Bytes <= 0 )
		return 0;
	Take = (ULONG)Bytes < Space ? (ULONG)Bytes : Space;
	Take &= ~3UL; /* whole stereo frames */
	First = AHI_RING_BYTES - Write;
	if( First > Take )
		First = Take;
	memcpy( GRing + Write, Pcm, First );
	if( Take > First )
		memcpy( GRing, (const UBYTE*)Pcm + First, Take - First );
	GRingWrite = ( Write + Take ) & ( AHI_RING_BYTES - 1 );
	return (int)Take;
}

void AmigaAHIMusicStop( void )
{
	if( !GCtrl )
		return;
	GMusicRunning = 0;
	AHI_SetSound( GMusicChannel, AHI_NOSOUND, 0, 0, GCtrl, AHISF_IMM );
	AHI_SetSound( GMusicChannel, AHI_NOSOUND, 0, 0, GCtrl, AHISF_NONE );
	/* The SoundFunc may run from an interrupt. */
	Disable();
	GRingRead = GRingWrite = 0;
	GMusicCurrent = -1;
	Enable();
}

void AmigaAHIMusicStart( int Rate )
{
	if( !GCtrl )
		return;
	GMusicRunning = 0;
	GMusicCurrent = -1;
	/* Blocks/underruns accumulate over the session (reported on exit). */
	RingRead( (UBYTE*)GMusicBuffer[0], GMusicBufferBytes );
	GMusicRunning = 1;
	GMusicRate = Rate > 0 ? (ULONG)Rate : GMixRate;
	AHI_SetFreq( GMusicChannel, GMusicRate, GCtrl, AHISF_IMM );
	AHI_SetVol( GMusicChannel, 0x10000, 0x8000, GCtrl, AHISF_IMM );
	AHI_SetSound( GMusicChannel, AHI_MUSIC_SOUND0, 0, 0, GCtrl, AHISF_IMM );
}

int AmigaAHIMusicBlocks( void )
{
	return GMusicBlocks;
}

int AmigaAHIMusicUnderruns( void )
{
	return GMusicUnderruns;
}

unsigned int AmigaAHIMusicUnderrunTick( int Index )
{
	return ( Index >= 0 && Index < AHI_UNDERRUN_LOG && Index < GMusicUnderruns ) ? GUnderrunTick[Index] : 0;
}
