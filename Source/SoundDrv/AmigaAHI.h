/*=============================================================================
	AmigaAHI.h: native AHI audio backend for the Amiga SoundDrv.

	Plain C interface (no exec/types.h) so Null.cpp can use it next to the
	engine's own BYTE/WORD types. AHI mixes the effect channels itself; one
	extra channel streams the libmodplug music from a ring buffer.
=============================================================================*/

#ifndef _AMIGA_AHI_H_
#define _AMIGA_AHI_H_

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AmigaAHISample AmigaAHISample;

/* Opens ahi.device and allocates Channels effect channels plus one music
   channel. Returns 0 on success; *ActualRate is the real mixing rate. */
int  AmigaAHIOpen( int Rate, int Channels, int* ActualRate );
void AmigaAHIClose( void );
const char* AmigaAHIError( void );

/* Decodes a RIFF/WAVE PCM file (8/16 bit, mono/stereo) into an AHI sound. */
AmigaAHISample* AmigaAHILoadWave( const void* Data, int Length );
void AmigaAHIFreeSample( AmigaAHISample* Sample );

/* Volume is 0..65536 (1.0), Pan 0..65536 (32768 = centre). Pitch scales
   the sample's own rate. */
int  AmigaAHIPlay( int Channel, AmigaAHISample* Sample, int Loop, int Volume, int Pan, float Pitch );
void AmigaAHISetVolume( int Channel, int Volume, int Pan );
void AmigaAHIStop( int Channel );
void AmigaAHIStopAll( void );
int  AmigaAHIPlaying( int Channel );

/* Music: 16-bit signed stereo, big endian, at the Rate given to
   AmigaAHIMusicStart (AHI resamples it to the mixing rate). */
int  AmigaAHIMusicQueued( void );
int  AmigaAHIMusicWrite( const void* Pcm, int Bytes );
void AmigaAHIMusicStart( int Rate );
void AmigaAHIMusicStop( void );
int  AmigaAHIMusicBlocks( void );
int  AmigaAHIMusicUnderruns( void );
unsigned int AmigaAHIMusicUnderrunTick( int Index ); /* ms, first 8 */

/* Stops and frees everything; safe from emergency exit paths. */
void AmigaAHIEmergencyShutdown( void );

#ifdef __cplusplus
}
#endif

#endif
