// iOS only, of sdl.c. An app that has left the screen runs on for a moment, until iOS suspends it, and
// again when it is woken. It must not draw then: iOS ends one that uses OpenGL in the background. And
// what it drew last has to be done by when it is told that it is away.
//
// SDL tells this only to an event watch, in the middle of its event pump, and leaves the waiting to the
// app (docs/README-ios.md; on Android it waits itself). So here the event loop does not return while
// the app is away, and a frame that has begun goes on when it is back.
#ifndef HL_IOS_AWAY_H
#define HL_IOS_AWAY_H
#if defined(HL_IOS)
#include <SDL3/SDL.h>

static volatile bool ios_inactive = false; // may be told any time that it is away
static volatile bool ios_away = false;

static bool SDLCALL ios_app_event( void *data, SDL_Event *e ) {
	switch( e->type ) {
	case SDL_EVENT_WILL_ENTER_BACKGROUND: ios_inactive = true; break;
	case SDL_EVENT_DID_ENTER_BACKGROUND: ios_away = true; break;
	case SDL_EVENT_WILL_ENTER_FOREGROUND: ios_away = false; break;
	case SDL_EVENT_DID_ENTER_FOREGROUND: ios_inactive = ios_away = false; break;
	default: break;
	}
	return true;
}

static void hl_ios_away_init( void ) {
	SDL_RemoveEventWatch(ios_app_event, NULL);
	SDL_AddEventWatch(ios_app_event, NULL);
}

// SDL_PollEvent, but it returns only while the app may draw. It pumps once, waits if the app is away by
// then, and takes what is in the queue: not the other way round, as SDL frees the text of an event that
// was taken at the next pump.
static bool hl_ios_poll_event( SDL_Event *e ) {
	static bool pumped = false; // false again once the queue is empty
	if( !pumped ) {
		// Here and not in the watch, where another context than the app's may be current.
		if( ios_inactive && SDL_GL_GetCurrentContext() ) glFinish();
		SDL_PumpEvents();
		while( ios_away ) {
			hl_blocking(true);
			SDL_Delay(20);
			hl_blocking(false);
			SDL_PumpEvents();
		}
	}
	pumped = SDL_PeepEvents(e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) > 0;
	return pumped;
}
#endif
#endif
