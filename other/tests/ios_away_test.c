// libs/sdl/ios_away.h on any computer: an iOS app that has left the screen, and comes back. SDL's own
// events say so, pushed here as iOS would; no window opens. From the root, with Visual Studio's compiler:
//   cl /nologo /Iinclude\sdl\include other\tests\ios_away_test.c include\sdl\lib\x64\SDL3.lib /Fe:x64\ios_away_test.exe
//   copy include\sdl\lib\x64\SDL3.dll x64 && x64\ios_away_test.exe
#define HL_IOS
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdbool.h>

// what the header uses of HashLink, and of OpenGL
static int blocked = 0, blocks = 0, finishes = 0;
static bool context = true;
static void hl_blocking( bool b ) { blocked += b ? 1 : -1; if( b ) blocks++; }
static void glFinish( void ) { finishes++; }
#define SDL_GL_GetCurrentContext() ((SDL_GLContext)(context ? &context : NULL))

#include "../../libs/sdl/ios_away.h"

static int failures = 0;
static void check( bool ok, const char *what ) {
	if( ok ) return;
	failures++;
	printf("FAILED: %s\n", what);
}

static void tell( SDL_EventType type ) {
	SDL_Event e;
	SDL_zero(e);
	e.type = type;
	SDL_PushEvent(&e);
	// what SDL tells of the app itself is heard by watches only, and is never in the queue
	SDL_FlushEvents(SDL_EVENT_TERMINATING, SDL_EVENT_DID_ENTER_FOREGROUND);
}

// A frame of the app's: what is waiting is heard. How long that took, in ms.
static int frame( void ) {
	Uint64 start = SDL_GetTicks();
	SDL_Event e;
	while( hl_ios_poll_event(&e) ) {}
	return (int)(SDL_GetTicks() - start);
}

static int SDLCALL come_back( void *ms ) {
	SDL_Delay((Uint32)(intptr_t)ms);
	tell(SDL_EVENT_WILL_ENTER_FOREGROUND);
	return 0;
}

// iOS says it in the middle of SDL's event pump, where SDL also runs what other threads ask of this one.
static void SDLCALL leave( void *unused ) { tell(SDL_EVENT_DID_ENTER_BACKGROUND); }

static int SDLCALL ask_to_leave( void *unused ) {
	SDL_RunOnMainThread(leave, NULL, false);
	return 0;
}

// What is waiting while the app is away, looked at just before it comes back.
static bool still_waiting = false;
static int SDLCALL look_and_come_back( void *ms ) {
	SDL_Delay((Uint32)(intptr_t)ms);
	still_waiting = SDL_HasEvent(SDL_EVENT_TEXT_INPUT);
	tell(SDL_EVENT_WILL_ENTER_FOREGROUND);
	return 0;
}

int main( void ) {
	if( !SDL_Init(SDL_INIT_EVENTS) ) { printf("SDL_Init: %s\n", SDL_GetError()); return 1; }
	hl_ios_away_init();

	check(frame() < 100, "on the screen: a frame does not wait");
	check(finishes == 0, "nor for the drawing");

	// Control Center, or the app switcher: still seen
	tell(SDL_EVENT_WILL_ENTER_BACKGROUND);
	check(frame() < 100, "about to leave: it goes on");
	finishes = 0;
	frame();
	check(finishes > 0, "but what it has drawn is done before it may be told that it is away");
	context = false;
	finishes = 0;
	frame();
	check(finishes == 0, "with no OpenGL there is nothing to finish");
	context = true;
	tell(SDL_EVENT_DID_ENTER_FOREGROUND);
	frame();
	finishes = 0;
	frame();
	check(finishes == 0, "it stayed after all: as before");

	// gone, for a while
	tell(SDL_EVENT_WILL_ENTER_BACKGROUND);
	frame();
	SDL_Thread *user = SDL_CreateThread(come_back, "user", (void *)(intptr_t)400);
	tell(SDL_EVENT_DID_ENTER_BACKGROUND);
	blocks = 0;
	int waited = frame();
	check(waited >= 300, "away: the frame is not gone on with");
	check(waited < 2000, "back: it is");
	check(blocks > 0, "meanwhile HashLink's other threads can collect garbage");
	check(blocked == 0, "and this one is its own again after");
	SDL_WaitThread(user, NULL);
	tell(SDL_EVENT_DID_ENTER_FOREGROUND);
	check(frame() < 100, "frames go on");

	// gone with an event still waiting: it is not lost, and not heard until the app is back
	user = SDL_CreateThread(come_back, "user", (void *)(intptr_t)300);
	tell(SDL_EVENT_KEY_DOWN);
	tell(SDL_EVENT_DID_ENTER_BACKGROUND);
	Uint64 start = SDL_GetTicks();
	SDL_Event e;
	bool heard = hl_ios_poll_event(&e);
	check(heard && e.type == SDL_EVENT_KEY_DOWN, "an event from before is kept");
	check(SDL_GetTicks() - start >= 200, "for when the app is back");
	SDL_WaitThread(user, NULL);

	// gone in the very pump that the next event is taken after. SDL frees a taken event's text at the next
	// pump, and there are many while the app is away: it has to be left in the queue till then.
	frame();
	SDL_WaitThread(SDL_CreateThread(ask_to_leave, "ios", NULL), NULL);
	tell(SDL_EVENT_TEXT_INPUT);
	user = SDL_CreateThread(look_and_come_back, "user", (void *)(intptr_t)300);
	start = SDL_GetTicks();
	heard = hl_ios_poll_event(&e);
	check(SDL_GetTicks() - start >= 200, "told in the pump: it waits as well");
	check(heard && e.type == SDL_EVENT_TEXT_INPUT, "and the text is heard");
	check(still_waiting, "which was not taken before the app was back");
	SDL_WaitThread(user, NULL);

	SDL_Quit();
	if( failures == 0 ) printf("ios_away: passed\n");
	return failures == 0 ? 0 : 1;
}
