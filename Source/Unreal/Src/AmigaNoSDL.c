/*=============================================================================
	AmigaNoSDL.c: native replacement for the SDL 1.2 library calls UE makes
	in the native MiniGL build (UE_AMIGA_NO_SDL).

	The engine still uses the SDL types and SDL2-style API through
	SDL12Compat; this file implements the SDL 1.2 functions underneath
	directly on AmigaOS, reproducing what the CGX/AHI/lowlevel SDL 1.2 port
	did for a program that never opens an SDL video surface:
	  - timing: timer.device (ReadEClock, TR_ADDREQUEST)
	  - events: a private queue (SDL_PushEvent) plus lowlevel.library
	    joystick polling exactly like SDL's amigaos joystick driver
	  - video: no SDL surface exists; mode queries answer like SDL 1.2's
	    CGX driver did before a mode was set (any fullscreen size, 0x0 desktop)
	  - audio: lives in SoundDrv/AmigaAHI.c; SDL_CloseAudio shuts it down
	    on emergency exits.
=============================================================================*/

#include <SDL.h>

#include <exec/exec.h>
#include <devices/timer.h>
#include <libraries/lowlevel.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <proto/lowlevel.h>
#include <string.h>

extern void AmigaAHIEmergencyShutdown( void );

#ifdef __CLIB2__
/* libnix opens intuition.library automatically and the SDL build got it
   from SDL; clib2 does neither, so open it before the game runs. */
#include <intuition/intuitionbase.h>
struct IntuitionBase* IntuitionBase = NULL;

__attribute__((constructor)) static void AmigaOpenIntuition( void )
{
	IntuitionBase = (struct IntuitionBase*)OpenLibrary( (STRPTR)"intuition.library", 39 );
}

__attribute__((destructor)) static void AmigaCloseIntuition( void )
{
	if( IntuitionBase )
		CloseLibrary( (struct Library*)IntuitionBase );
	IntuitionBase = NULL;
}
#endif

/*-----------------------------------------------------------------------------
	Errors and init state.
-----------------------------------------------------------------------------*/

static char   GErrorText[128] = "";
static Uint32 GInitFlags = 0;

char* SDL_GetError( void )
{
	return GErrorText;
}

void SDL_SetError( const char* Fmt, ... )
{
	strncpy( GErrorText, Fmt, sizeof(GErrorText) - 1 );
	GErrorText[sizeof(GErrorText) - 1] = 0;
}

void SDL_ClearError( void )
{
	GErrorText[0] = 0;
}

/*-----------------------------------------------------------------------------
	Timing.
-----------------------------------------------------------------------------*/

struct Device* TimerBase = NULL;
static struct MsgPort*     GTimerPort = NULL;
static struct timerequest* GTimerReq = NULL;
static struct EClockVal    GTimerStart;
static ULONG               GEClockFreq = 0;

static int AmigaTimerOpen( void )
{
	if( TimerBase )
		return 1;
	if( !(GTimerPort = CreateMsgPort()) )
		return 0;
	if( !(GTimerReq = (struct timerequest*)CreateIORequest( GTimerPort, sizeof(struct timerequest) )) )
	{
		DeleteMsgPort( GTimerPort );
		GTimerPort = NULL;
		return 0;
	}
	if( OpenDevice( (STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest*)GTimerReq, 0 ) != 0 )
	{
		DeleteIORequest( (struct IORequest*)GTimerReq );
		DeleteMsgPort( GTimerPort );
		GTimerReq = NULL;
		GTimerPort = NULL;
		return 0;
	}
	TimerBase = GTimerReq->tr_node.io_Device;
	GEClockFreq = ReadEClock( &GTimerStart );
	return 1;
}

static void AmigaTimerClose( void )
{
	if( !TimerBase )
		return;
	CloseDevice( (struct IORequest*)GTimerReq );
	DeleteIORequest( (struct IORequest*)GTimerReq );
	DeleteMsgPort( GTimerPort );
	GTimerReq = NULL;
	GTimerPort = NULL;
	TimerBase = NULL;
}

/* Milliseconds since the first call (SDL_GetTicks semantics). */
unsigned int AmigaTicksMs( void )
{
	struct EClockVal Now;
	unsigned long long Elapsed;
	if( !TimerBase && !AmigaTimerOpen() )
		return 0;
	ReadEClock( &Now );
	Elapsed = ( ( (unsigned long long)Now.ev_hi << 32 ) | Now.ev_lo )
		- ( ( (unsigned long long)GTimerStart.ev_hi << 32 ) | GTimerStart.ev_lo );
	return (unsigned int)( Elapsed * 1000ULL / GEClockFreq );
}

Uint32 SDL_GetTicks( void )
{
	return AmigaTicksMs();
}

void SDL_Delay( Uint32 Ms )
{
	if( !Ms || ( !TimerBase && !AmigaTimerOpen() ) )
		return;
	GTimerReq->tr_node.io_Command = TR_ADDREQUEST;
	GTimerReq->tr_time.tv_secs = Ms / 1000;
	GTimerReq->tr_time.tv_micro = ( Ms % 1000 ) * 1000;
	DoIO( (struct IORequest*)GTimerReq );
}

/*-----------------------------------------------------------------------------
	Joystick: SDL 1.2 amigaos driver semantics (lowlevel.library).
	Index 0 is game port 2 (ReadJoyPort(1)), index 1 is port 1 (mouse port).
-----------------------------------------------------------------------------*/

struct Library* LowLevelBase = NULL;

struct _SDL_Joystick
{
	int   Index;
	int   NumButtons;
	ULONG State;
};

static SDL_Joystick GJoystick[2];
static int          GJoystickOpen[2] = { 0, 0 };
static int          GJoystickEvents = SDL_ENABLE;

static const ULONG GJoyButtons[7] =
{
	JPF_BUTTON_RED, JPF_BUTTON_BLUE, JPF_BUTTON_PLAY, JPF_BUTTON_YELLOW,
	JPF_BUTTON_GREEN, JPF_BUTTON_FORWARD, JPF_BUTTON_REVERSE,
};

int SDL_NumJoysticks( void )
{
	return LowLevelBase ? 2 : 0;
}

SDL_Joystick* SDL_JoystickOpen( int Index )
{
	ULONG Data = 0;
	int i;
	if( !LowLevelBase || Index < 0 || Index > 1 )
	{
		SDL_SetError( "No joystick available with that index" );
		return NULL;
	}
	/* lowlevel needs a few reads to identify the controller type. */
	for( i = 0; i < 20; ++i )
	{
		Data = ReadJoyPort( Index == 0 ? 1 : 0 );
		Delay( 1 );
	}
	GJoystick[Index].Index = Index;
	GJoystick[Index].NumButtons = ( Data & JP_TYPE_MASK ) == JP_TYPE_GAMECTLR ? 7 : 3;
	GJoystick[Index].State = 0;
	GJoystickOpen[Index] = 1;
	return &GJoystick[Index];
}

void SDL_JoystickClose( SDL_Joystick* Joystick )
{
	if( Joystick && Joystick >= &GJoystick[0] && Joystick <= &GJoystick[1] )
		GJoystickOpen[Joystick->Index] = 0;
}

int SDL_JoystickEventState( int State )
{
	if( State == SDL_QUERY )
		return GJoystickEvents;
	GJoystickEvents = State ? SDL_ENABLE : SDL_IGNORE;
	return GJoystickEvents;
}

/*-----------------------------------------------------------------------------
	Event queue.
-----------------------------------------------------------------------------*/

#define AMIGA_EVENT_QUEUE 64
static SDL_Event GQueue[AMIGA_EVENT_QUEUE];
static int       GQueueHead = 0;
static int       GQueueCount = 0;

int SDL_PushEvent( SDL_Event* Event )
{
	if( !Event || GQueueCount >= AMIGA_EVENT_QUEUE )
		return -1;
	GQueue[( GQueueHead + GQueueCount ) % AMIGA_EVENT_QUEUE] = *Event;
	++GQueueCount;
	return 0;
}

static void PushAxis( int Which, int Axis, int Value )
{
	SDL_Event Ev;
	memset( &Ev, 0, sizeof(Ev) );
	Ev.jaxis.type = SDL_JOYAXISMOTION;
	Ev.jaxis.which = (Uint8)Which;
	Ev.jaxis.axis = (Uint8)Axis;
	Ev.jaxis.value = (Sint16)Value;
	SDL_PushEvent( &Ev );
}

static void PushButton( int Which, int Button, int Pressed )
{
	SDL_Event Ev;
	memset( &Ev, 0, sizeof(Ev) );
	Ev.jbutton.type = Pressed ? SDL_JOYBUTTONDOWN : SDL_JOYBUTTONUP;
	Ev.jbutton.which = (Uint8)Which;
	Ev.jbutton.button = (Uint8)Button;
	Ev.jbutton.state = Pressed ? SDL_PRESSED : SDL_RELEASED;
	SDL_PushEvent( &Ev );
}

/* Same transitions and values (+-257) as SDL_SYS_JoystickUpdate. */
static void UpdateJoystick( SDL_Joystick* J )
{
	ULONG Data = ReadJoyPort( J->Index == 0 ? 1 : 0 );
	ULONG Old = J->State;
	int i;
	if( Data & JP_DIRECTION_MASK )
	{
		if( Data & ( JPF_JOY_UP | JPF_JOY_DOWN ) )
		{
			if( Data & JPF_JOY_DOWN )
			{
				if( !( Old & JPF_JOY_DOWN ) )
					PushAxis( J->Index, 1, 257 );
			}
			else if( !( Old & JPF_JOY_UP ) )
				PushAxis( J->Index, 1, -257 );
		}
		else if( Old & ( JPF_JOY_UP | JPF_JOY_DOWN ) )
			PushAxis( J->Index, 1, 0 );
		if( Data & ( JPF_JOY_LEFT | JPF_JOY_RIGHT ) )
		{
			if( Data & JPF_JOY_LEFT )
			{
				if( !( Old & JPF_JOY_LEFT ) )
					PushAxis( J->Index, 0, -257 );
			}
			else if( !( Old & JPF_JOY_RIGHT ) )
				PushAxis( J->Index, 0, 257 );
		}
		else if( Old & ( JPF_JOY_LEFT | JPF_JOY_RIGHT ) )
			PushAxis( J->Index, 0, 0 );
	}
	else
	{
		if( Old & ( JPF_JOY_LEFT | JPF_JOY_RIGHT ) )
			PushAxis( J->Index, 0, 0 );
		if( Old & ( JPF_JOY_UP | JPF_JOY_DOWN ) )
			PushAxis( J->Index, 1, 0 );
	}
	for( i = 0; i < J->NumButtons; ++i )
	{
		if( Data & GJoyButtons[i] )
		{
			if( i == 1 )
				Data &= ~GJoyButtons[2];
			if( !( Old & GJoyButtons[i] ) )
				PushButton( J->Index, i, 1 );
		}
		else if( Old & GJoyButtons[i] )
			PushButton( J->Index, i, 0 );
	}
	J->State = Data;
}

static void PumpEvents( void )
{
	int i;
	if( GJoystickEvents != SDL_ENABLE )
		return;
	for( i = 0; i < 2; ++i )
		if( GJoystickOpen[i] )
			UpdateJoystick( &GJoystick[i] );
}

int SDL_PollEvent( SDL_Event* Event )
{
	if( !GQueueCount )
		PumpEvents();
	if( !GQueueCount )
		return 0;
	if( Event )
	{
		*Event = GQueue[GQueueHead];
		GQueueHead = ( GQueueHead + 1 ) % AMIGA_EVENT_QUEUE;
		--GQueueCount;
	}
	return 1;
}

/*-----------------------------------------------------------------------------
	Init / quit.
-----------------------------------------------------------------------------*/

int SDL_InitSubSystem( Uint32 Flags )
{
	if( ( Flags & SDL_INIT_TIMER ) || ( Flags & SDL_INIT_VIDEO ) )
		AmigaTimerOpen();
	if( ( Flags & SDL_INIT_JOYSTICK ) && !LowLevelBase )
		LowLevelBase = OpenLibrary( (STRPTR)"lowlevel.library", 37 );
	GInitFlags |= Flags & ~SDL_INIT_AUDIO; /* audio is native AHI, not SDL */
	return 0;
}

int SDL_Init( Uint32 Flags )
{
	return SDL_InitSubSystem( Flags );
}

void SDL_QuitSubSystem( Uint32 Flags )
{
	if( ( Flags & SDL_INIT_JOYSTICK ) && LowLevelBase )
	{
		GJoystickOpen[0] = GJoystickOpen[1] = 0;
		CloseLibrary( LowLevelBase );
		LowLevelBase = NULL;
	}
	GInitFlags &= ~Flags;
}

Uint32 SDL_WasInit( Uint32 Flags )
{
	return GInitFlags & ( Flags ? Flags : 0xffffffffUL );
}

void SDL_Quit( void )
{
	SDL_QuitSubSystem( SDL_INIT_EVERYTHING );
	GQueueCount = 0;
	AmigaTimerClose();
}

/*-----------------------------------------------------------------------------
	Audio: native AHI in SoundDrv. These two are only used on the emergency
	exit paths, which must silence and free the hardware before exiting.
-----------------------------------------------------------------------------*/

void SDL_PauseAudio( int Pause )
{
	(void)Pause;
}

void SDL_CloseAudio( void )
{
	AmigaAHIEmergencyShutdown();
}

/*-----------------------------------------------------------------------------
	Window manager / input state. Without an SDL video surface these only
	track state, as SDL 1.2 did; the native MiniGL window owns the pointer.
-----------------------------------------------------------------------------*/

/* SDL's CGX window pointer, read by AmigaRawMouse.c's SDL-window helpers.
   No SDL window ever exists here; those helpers handle NULL. */
unsigned long _sdl_windowaddr = 0;

static int GCursorVisible = 1;
static int GGrab = SDL_GRAB_OFF;
static int GUnicode = 0;

int SDL_ShowCursor( int Toggle )
{
	const int Was = GCursorVisible ? SDL_ENABLE : SDL_DISABLE;
	if( Toggle >= 0 )
		GCursorVisible = Toggle != 0;
	return Was;
}

SDL_GrabMode SDL_WM_GrabInput( SDL_GrabMode Mode )
{
	if( Mode != SDL_GRAB_QUERY )
		GGrab = Mode;
	return (SDL_GrabMode)GGrab;
}

void SDL_WM_SetCaption( const char* Title, const char* Icon )
{
	(void)Title;
	(void)Icon;
}

void SDL_WarpMouse( Uint16 X, Uint16 Y )
{
	(void)X;
	(void)Y;
}

int SDL_EnableKeyRepeat( int Delay, int Interval )
{
	(void)Delay;
	(void)Interval;
	return 0;
}

int SDL_EnableUNICODE( int Enable )
{
	const int Was = GUnicode;
	if( Enable >= 0 )
		GUnicode = Enable;
	return Was;
}

Uint8 SDL_GetAppState( void )
{
	/* SDL_VideoInit set all three; no SDL window ever changes them here. */
	return ( GInitFlags & SDL_INIT_VIDEO ) ? ( SDL_APPACTIVE | SDL_APPINPUTFOCUS | SDL_APPMOUSEFOCUS ) : 0;
}

/*-----------------------------------------------------------------------------
	Video: never opened in the native MiniGL build.
-----------------------------------------------------------------------------*/

static SDL_PixelFormat GFormat =
{
	NULL, 16, 2, 3, 2, 3, 8, 11, 5, 0, 0,
	0xF800, 0x07E0, 0x001F, 0, 0, 255
};
static SDL_VideoInfo GVideoInfo;

const SDL_VideoInfo* SDL_GetVideoInfo( void )
{
	GVideoInfo.vfmt = &GFormat;
	GVideoInfo.current_w = 0; /* 0x0 until a mode is set, as in SDL 1.2 */
	GVideoInfo.current_h = 0;
	return &GVideoInfo;
}

SDL_Rect** SDL_ListModes( SDL_PixelFormat* Format, Uint32 Flags )
{
	(void)Format;
	/* CGX_ListModes: any size in fullscreen. */
	return ( Flags & SDL_FULLSCREEN ) ? (SDL_Rect**)-1 : (SDL_Rect**)0;
}

int SDL_VideoModeOK( int W, int H, int Bpp, Uint32 Flags )
{
	(void)W; (void)H; (void)Flags;
	return Bpp;
}

char* SDL_VideoDriverName( char* Name, int MaxLen )
{
	if( !Name || MaxLen <= 0 )
		return NULL;
	strncpy( Name, "amiga-native", MaxLen - 1 );
	Name[MaxLen - 1] = 0;
	return Name;
}

SDL_Surface* SDL_SetVideoMode( int W, int H, int Bpp, Uint32 Flags )
{
	(void)W; (void)H; (void)Bpp; (void)Flags;
	SDL_SetError( "SDL video is not available in the native MiniGL build" );
	return NULL;
}

SDL_Surface* SDL_GetVideoSurface( void )
{
	return NULL;
}

int SDL_Flip( SDL_Surface* Screen )
{
	(void)Screen;
	return -1;
}

void SDL_GL_SwapBuffers( void )
{
}

int SDL_LockSurface( SDL_Surface* Surface )
{
	(void)Surface;
	return -1;
}

void SDL_UnlockSurface( SDL_Surface* Surface )
{
	(void)Surface;
}

Uint32 SDL_MapRGB( const SDL_PixelFormat* const Format, const Uint8 R, const Uint8 G, const Uint8 B )
{
	if( !Format )
		return 0;
	return ( (Uint32)( R >> Format->Rloss ) << Format->Rshift )
		| ( (Uint32)( G >> Format->Gloss ) << Format->Gshift )
		| ( (Uint32)( B >> Format->Bloss ) << Format->Bshift )
		| Format->Amask;
}

int SDL_SetGamma( float Red, float Green, float Blue )
{
	(void)Red; (void)Green; (void)Blue;
	return -1;
}
