// The library of WheelPosition.hx: puts a wheel event in SDL's queue, as a mouse over a window would.
#define HL_NAME(n) wheel_test_##n
#include <hl.h>
#include <SDL3/SDL.h>

HL_PRIM bool HL_NAME(push)( double scroll_x, double scroll_y, double mouse_x, double mouse_y, bool flipped ) {
	SDL_Event e;
	SDL_zero(e);
	e.type = SDL_EVENT_MOUSE_WHEEL;
	e.wheel.x = (float)scroll_x;
	e.wheel.y = (float)scroll_y;
	e.wheel.mouse_x = (float)mouse_x;
	e.wheel.mouse_y = (float)mouse_y;
	e.wheel.direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
	return SDL_PushEvent(&e);
}

DEFINE_PRIM(_BOOL, push, _F64 _F64 _F64 _F64 _BOOL);
