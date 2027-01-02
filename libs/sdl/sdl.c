#define HL_NAME(n) sdl_##n

#include <hl.h>
#include "hlsystem.h"

#include <locale.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_vulkan.h>

#ifdef HL_ANDROID
// SDL3 no longer pulls SDL_main.h (where SDL_SetMainReady lives) in via SDL.h.
#	define SDL_MAIN_HANDLED
#	include <SDL3/SDL_main.h>
#endif

#if defined (HL_IOS) || defined(HL_TVOS)
#	include <OpenGLES/ES3/gl.h>
#	include <OpenGLES/ES3/glext.h>
#endif
#include "ios_away.h"

#ifndef SDL_MAJOR_VERSION
#	error "SDL3 SDK not found in hl/include/sdl/"
#endif

#define TWIN _ABSTRACT(sdl_window)
#define TGL _ABSTRACT(sdl_gl)
#define _SURF _ABSTRACT(sdl_surface)

typedef struct {
	int x;
	int y;
	int w;
	int h;
	int style;
} wsave_pos;

typedef enum {
	Quit,
	MouseMove,
	MouseLeave,
	MouseDown,
	MouseUp,
	MouseWheel,
	WindowState,
	KeyDown,
	KeyUp,
	TextInput,
	TextEditing,
	GControllerAdded = 100,
	GControllerRemoved,
	GControllerDown,
	GControllerUp,
	GControllerAxis,
	TouchDown = 200,
	TouchUp,
	TouchMove,
	TouchCancel,
	JoystickAxisMotion = 300,
	JoystickBallMotion,
	JoystickHatMotion,
	JoystickButtonDown,
	JoystickButtonUp,
	JoystickAdded,
	JoystickRemoved,
	DropStart = 400,
	DropFile,
	DropText,
	DropEnd,
	KeyMapChanged = 500,
} event_type;

typedef enum {
	Show,
	Hide,
	Expose,
	Move,
	Resize,
	Minimize,
	Maximize,
	Restore,
	Enter,
	Leave,
	Focus,
	Blur,
	Close
} ws_change;

typedef struct {
	hl_type *t;
	event_type type;
	int mouseX;
	int mouseY;
	int mouseXRel;
	int mouseYRel;
	int button;
	int wheelDelta;
	ws_change state;
	int keyCode;
	int scanCode;
	bool keyRepeat;
	int reference;
	int value;
	int __unused;
	int window;
	vbyte* dropFile;
	vbyte* text;
	int editStart;
	int editLength;
} event_data;

static bool isGlOptionsSet = false;


HL_PRIM bool HL_NAME(init_once)() {
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
#	ifdef HL_ANDROID
	// Pure HL binary has no Activity/SDL_main; tell SDL init was set up
	SDL_SetMainReady();
#	endif
	if( !SDL_Init( SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_GAMEPAD ) ) {
		hl_error("SDL_Init failed: %s", hl_to_utf16(SDL_GetError()));
		return false;
	}
#	ifdef HL_IOS
	hl_ios_away_init();
#	endif
	setlocale(LC_ALL, "C");
#	ifdef _WIN32
	// Set the internal windows timer period to 1ms (will give accurate sleep for vsync)
	timeBeginPeriod(1);
#	endif
	// default GL parameters
	if (!isGlOptionsSet) {
#ifdef HL_MOBILE
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#endif
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	}

	return true;
}

HL_PRIM void HL_NAME(gl_options)( int major, int minor, int depth, int stencil, int flags, int samples ) {
	isGlOptionsSet = true;
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, depth);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, stencil);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, (flags&1));
	if( flags&2 )
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	else if( flags&4 )
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
	else if( flags&8 )
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	else {
#ifdef HL_MOBILE
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
	}

	if (samples > 1) {
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples);
	}
}
static bool hint_window_grab_keyboard = false;

HL_PRIM bool HL_NAME(hint_value)( vbyte* name, vbyte* value) {
	if( strcmp( (char*)name, "SDL_GRAB_KEYBOARD" ) == 0 )
		hint_window_grab_keyboard = value != 0;
	return SDL_SetHint((char*)name, (char*)value) == true;
}

HL_PRIM int HL_NAME(event_poll)( SDL_Event *e ) {
	return SDL_PollEvent(e);
}

// Sizes and mouse positions cross this binding in pixels, as heaps draws in them. SDL speaks
// window coordinates, which on a high pixel density window (macOS Retina: see win_create_ex)
// are points, density pixels each; elsewhere the density is 1 and these change nothing.
static float win_density( SDL_Window *win ) {
	float d = win ? SDL_GetWindowPixelDensity(win) : 0;
	return d > 0 ? d : 1;
}

static float id_density( SDL_WindowID id ) {
	return win_density(SDL_GetWindowFromID(id));
}

#include "ios_safe_area.h"
#ifdef HL_IOS
// A position in the window's pixels, made relative to the safe area Heaps takes for the window.
static void ios_from_screen( SDL_WindowID id, int *x, int *y ) {
	int sx, sy, sw, sh;
	hl_ios_safe_rect(SDL_GetWindowFromID(id), &sx, &sy, &sw, &sh, NULL);
	*x -= sx;
	*y -= sy;
}
// The same for a touch: SDL gives it as 0..1 of the whole window, Heaps wants 0..10000 of its own.
static void ios_touch( SDL_WindowID id, float tx, float ty, int *x, int *y ) {
	int sx, sy, sw, sh, pw = 0, ph = 0;
	SDL_Window *win = SDL_GetWindowFromID(id);
	if( !win ) { int n = 0; SDL_Window **all = SDL_GetWindows(&n); if( all ) { if( n > 0 ) win = all[0]; SDL_free(all); } }
	hl_ios_safe_rect(win, &sx, &sy, &sw, &sh, NULL);
	if( win ) SDL_GetWindowSizeInPixels(win, &pw, &ph);
	if( sw <= 0 || sh <= 0 ) { *x = (int)(tx*10000); *y = (int)(ty*10000); return; }
	*x = (int)((tx * pw - sx) * 10000 / sw);
	*y = (int)((ty * ph - sy) * 10000 / sh);
}
#else
#	define ios_from_screen(id,x,y)
#	define ios_touch(id,tx,ty,x,y) (*(x) = (int)((tx)*10000), *(y) = (int)((ty)*10000))
#endif

HL_PRIM bool HL_NAME(event_loop)( event_data *event ) {
	while (true) {
		SDL_Event e;
#ifdef HL_IOS
		if ( !hl_ios_poll_event(&e) ) break;
#else
		if ( !SDL_PollEvent(&e) ) break;
#endif
		hl_gc_write_barrier(&event->text);
		event->text = NULL;

		// Handle window events first to make porting easier
		if( e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST)
		{
			event->type = WindowState;
			event->window = e.window.windowID;
			switch (e.type) {
			case SDL_EVENT_WINDOW_SHOWN:
				event->state = Show;
				break;
			case SDL_EVENT_WINDOW_HIDDEN:
				event->state = Hide;
				break;
			case SDL_EVENT_WINDOW_EXPOSED:
				event->state = Expose;
				break;
			case SDL_EVENT_WINDOW_MOVED:
				event->state = Move;
				break;
			case SDL_EVENT_WINDOW_RESIZED:
			// the window moved to a display of another pixel density: same points, other pixels
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
#ifdef HL_IOS
			// rotation moves the notch to another side: the size Heaps is shown changes
			case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
#endif
				event->state = Resize;
				break;
			case SDL_EVENT_WINDOW_MINIMIZED:
				event->state = Minimize;
				break;
			case SDL_EVENT_WINDOW_MAXIMIZED:
				event->state = Maximize;
				break;
			case SDL_EVENT_WINDOW_RESTORED:
				event->state = Restore;
				break;
			case SDL_EVENT_WINDOW_MOUSE_ENTER:
				event->state = Enter;
				break;
			case SDL_EVENT_WINDOW_MOUSE_LEAVE:
				event->state = Leave;
				break;
			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				event->state = Focus;
				break;
			case SDL_EVENT_WINDOW_FOCUS_LOST:
				event->state = Blur;
				break;
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				event->state = Close;
				break;
			default:
				//printf("Unknown window state code %d\\n", e.window.event);
				continue;
			}
			return true;
		}

		switch (e.type) {
		case SDL_EVENT_QUIT:
			event->type = Quit;
			break;
		case SDL_EVENT_MOUSE_MOTION:
			event->type = MouseMove;
			event->window = e.motion.windowID;
			{
				float d = id_density(e.motion.windowID);
				event->mouseX = e.motion.x * d;
				event->mouseY = e.motion.y * d;
				event->mouseXRel = e.motion.xrel * d;
				event->mouseYRel = e.motion.yrel * d;
				ios_from_screen(e.motion.windowID, &event->mouseX, &event->mouseY);
			}
			break;
		case SDL_EVENT_KEY_DOWN:
			event->type = KeyDown;
			event->window = e.key.windowID;
			event->keyCode = e.key.key;
			event->scanCode = e.key.scancode;
			event->keyRepeat = e.key.repeat != 0;
			break;
		case SDL_EVENT_KEY_UP:
			event->type = KeyUp;
			event->window = e.key.windowID;
			event->keyCode = e.key.key;
			event->scanCode = e.key.scancode;
			break;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			event->type = MouseDown;
			event->window = e.button.windowID;
			event->button = e.button.button;
			{
				float d = id_density(e.button.windowID);
				event->mouseX = e.button.x * d;
				event->mouseY = e.button.y * d;
				ios_from_screen(e.button.windowID, &event->mouseX, &event->mouseY);
			}
			break;
		case SDL_EVENT_MOUSE_BUTTON_UP:
			event->type = MouseUp;
			event->window = e.button.windowID;
			event->button = e.button.button;
			{
				float d = id_density(e.button.windowID);
				event->mouseX = e.button.x * d;
				event->mouseY = e.button.y * d;
				ios_from_screen(e.button.windowID, &event->mouseX, &event->mouseY);
			}
			break;
		case SDL_EVENT_FINGER_DOWN:
			event->type = TouchDown;
			ios_touch(e.tfinger.windowID, e.tfinger.x, e.tfinger.y, &event->mouseX, &event->mouseY);
			event->reference = (int)e.tfinger.fingerID;
			break;
		case SDL_EVENT_FINGER_MOTION:
			event->type = TouchMove;
			ios_touch(e.tfinger.windowID, e.tfinger.x, e.tfinger.y, &event->mouseX, &event->mouseY);
			event->reference = (int)e.tfinger.fingerID;
			break;
		case SDL_EVENT_FINGER_UP:
			event->type = TouchUp;
			ios_touch(e.tfinger.windowID, e.tfinger.x, e.tfinger.y, &event->mouseX, &event->mouseY);
			event->reference = (int)e.tfinger.fingerID;
			break;
		case SDL_EVENT_FINGER_CANCELED:
			// the system took the touch (a back gesture, the notification shade):
			// the finger is gone, but it was not lifted on anything
			event->type = TouchCancel;
			ios_touch(e.tfinger.windowID, e.tfinger.x, e.tfinger.y, &event->mouseX, &event->mouseY);
			event->reference = (int)e.tfinger.fingerID;
			break;
		case SDL_EVENT_MOUSE_WHEEL:
			event->type = MouseWheel;
			event->window = e.wheel.windowID;
			event->wheelDelta = e.wheel.y;
#						if SDL_VERSION_ATLEAST(2,0,4)
			if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) event->wheelDelta *= -1;
#						endif
			{
				float d = id_density(e.wheel.windowID);
				event->mouseX = e.wheel.mouse_x * d;
				event->mouseY = e.wheel.mouse_y * d;
				ios_from_screen(e.wheel.windowID, &event->mouseX, &event->mouseY);
			}
			break;
		case SDL_EVENT_TEXT_EDITING:
			event->type = TextEditing;
			event->window = e.edit.windowID;
			event->text = hl_copy_bytes((const vbyte*)e.edit.text, (int)strlen(e.edit.text) + 1);
			event->editStart = e.edit.start;
			event->editLength = e.edit.length;
			break;
		case SDL_EVENT_TEXT_INPUT:
			event->type = TextInput;
			event->window = e.text.windowID;
			event->text = hl_copy_bytes((const vbyte*)e.text.text, (int)strlen(e.text.text) + 1);
			event->keyCode = *(int*)e.text.text;
			event->keyCode &= e.text.text[0] ? e.text.text[1] ? e.text.text[2] ? e.text.text[3] ? 0xFFFFFFFF : 0xFFFFFF : 0xFFFF : 0xFF : 0;
			break;
		case SDL_EVENT_GAMEPAD_ADDED:
			event->type = GControllerAdded;
			event->reference = e.gdevice.which;
			break;
		case SDL_EVENT_GAMEPAD_REMOVED:
			event->type = GControllerRemoved;
			event->reference = e.gdevice.which;
			break;
		case SDL_EVENT_GAMEPAD_BUTTON_DOWN :
			event->type = GControllerDown;
			event->reference = e.gbutton.which;
			event->button = e.gbutton.button;
			break;
		case SDL_EVENT_GAMEPAD_BUTTON_UP:
			event->type = GControllerUp;
			event->reference = e.gbutton.which;
			event->button = e.gbutton.button;
			break;
		case SDL_EVENT_GAMEPAD_AXIS_MOTION :
			event->type = GControllerAxis;
			event->reference = e.gaxis.which;
			event->button = e.gaxis.axis;
			event->value = e.gaxis.value;
			break;
		case SDL_EVENT_JOYSTICK_AXIS_MOTION:
			event->type = JoystickAxisMotion;
			event->reference = e.jaxis.which;
			event->button = e.jaxis.axis;
			event->value = e.jaxis.value;
			break;
		case SDL_EVENT_JOYSTICK_BALL_MOTION:
			event->type = JoystickBallMotion;
			event->reference = e.jball.which;
			event->button = e.jball.ball;
			event->mouseXRel = e.jball.xrel;
			event->mouseYRel = e.jball.yrel;
			break;
		case SDL_EVENT_JOYSTICK_HAT_MOTION:
			event->type = JoystickHatMotion;
			event->reference = e.jhat.which;
			event->button = e.jhat.hat;
			event->value = e.jhat.value;
			break;
		case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
			event->type = JoystickButtonDown;
			event->reference = e.jbutton.which;
			event->button = e.jbutton.button;
			break;
		case SDL_EVENT_JOYSTICK_BUTTON_UP:
			event->type = JoystickButtonUp;
			event->reference = e.jbutton.which;
			event->button = e.jbutton.button;
			break;
		case SDL_EVENT_JOYSTICK_ADDED:
			event->type = JoystickAdded;
			event->reference = e.jdevice.which;
			break;
		case SDL_EVENT_JOYSTICK_REMOVED:
			event->type = JoystickRemoved;
			event->reference = e.jdevice.which;
			break;
		case SDL_EVENT_DROP_BEGIN:
			event->type = DropStart;
			event->window = e.drop.windowID;
			break;
		case SDL_EVENT_DROP_FILE: case SDL_EVENT_DROP_TEXT: {
			vbyte* bytes = hl_copy_bytes(e.drop.data, (int)strlen(e.drop.data) + 1);
			event->type = e.type == SDL_EVENT_DROP_FILE ? DropFile : DropText;
			hl_gc_write_barrier(&event->dropFile);
			event->dropFile = bytes;
			event->window = e.drop.windowID;
			break;
		}
		case SDL_EVENT_DROP_COMPLETE:
			event->type = DropEnd;
			event->window = e.drop.windowID;
			break;
		case SDL_EVENT_KEYMAP_CHANGED:
			event->type = KeyMapChanged;
			break;
		default:
			//printf("Unknown event type 0x%X\\n", e.type);
			continue;
		}
		return true;
	}
	return false;
}

HL_PRIM void HL_NAME(quit)() {
	SDL_Quit();
#	ifdef _WIN32
	timeEndPeriod(1);
#	endif
}

HL_PRIM void HL_NAME(delay)( int time ) {
	hl_blocking(true);
	SDL_Delay(time);
	hl_blocking(false);
}

// SDL2 compat: Assume display 0.
HL_PRIM int HL_NAME(get_screen_width)() {
	int count;
	SDL_DisplayID *displays = SDL_GetDisplays( &count );
	const SDL_DisplayMode *e = NULL;
	if( displays != NULL && count > 0 )
		e = SDL_GetCurrentDisplayMode(displays[0]);
	SDL_free( displays );
	return e != NULL ? e->w : 0;
}

// SDL2 compat: Assume display 0.
HL_PRIM int HL_NAME(get_screen_height)() {
	int count;
	SDL_DisplayID *displays = SDL_GetDisplays( &count );
	const SDL_DisplayMode *e = NULL;
	if( displays != NULL && count > 0 )
		e = SDL_GetCurrentDisplayMode(displays[0]);
	SDL_free( displays );
	return e != NULL ? e->h : 0;
}

HL_PRIM int HL_NAME(get_screen_width_of_window)(SDL_Window* win) {
	const SDL_DisplayMode *e = SDL_GetCurrentDisplayMode(win != NULL ? SDL_GetDisplayForWindow(win) : 0 );
	return e->w;
}

HL_PRIM int HL_NAME(get_screen_height_of_window)(SDL_Window* win) {
	const SDL_DisplayMode *e = SDL_GetCurrentDisplayMode(win != NULL ? SDL_GetDisplayForWindow(win) : 0 );
	return e->h;
}

HL_PRIM int HL_NAME(get_framerate)(SDL_Window* win) {
	const SDL_DisplayMode *e = SDL_GetCurrentDisplayMode(win != NULL ? SDL_GetDisplayForWindow(win) : 0 );
	return e->refresh_rate;
}

HL_PRIM void HL_NAME(message_box)(vbyte *title, vbyte *text, bool error) {
	hl_blocking(true);
	SDL_ShowSimpleMessageBox(error ? SDL_MESSAGEBOX_ERROR : 0, (char*)title, (char*)text, NULL);
	hl_blocking(false);
}


HL_PRIM void HL_NAME(set_vsync)(bool v) {
	SDL_GL_SetSwapInterval(v ? 1 : 0);
}

HL_PRIM bool HL_NAME(detect_win32)() {
#	ifdef _WIN32
	return true;
#	else
	return false;
#	endif
}

HL_PRIM void HL_NAME(win_start_text_input)( SDL_Window *win ) {
	SDL_SetEventEnabled(SDL_EVENT_TEXT_INPUT, true);
	SDL_SetEventEnabled(SDL_EVENT_TEXT_EDITING, true);
	SDL_StartTextInput(win);
}

// The kind of text being typed, which a soft keyboard is set up for: type is an SDL_TextInputType,
// capitalization an SDL_Capitalization. capitalization, autocorrect and multiline at -1 are left
// to SDL, which derives them from the type (autocorrect is then on, whatever the type).
HL_PRIM void HL_NAME(win_start_text_input_ex)( SDL_Window *win, int type, int capitalization, int autocorrect, int multiline ) {
	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetEventEnabled(SDL_EVENT_TEXT_INPUT, true);
	SDL_SetEventEnabled(SDL_EVENT_TEXT_EDITING, true);
	if( !props ) {
		SDL_StartTextInput(win);
		return;
	}
	SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, type);
	if( capitalization >= 0 ) SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, capitalization);
	if( autocorrect >= 0 ) SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, autocorrect != 0);
	if( multiline >= 0 ) SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, multiline != 0);
	// SDL keeps a copy of them
	SDL_StartTextInputWithProperties(win, props);
	SDL_DestroyProperties(props);
}

HL_PRIM void HL_NAME(win_stop_text_input)( SDL_Window *win ) {
	SDL_StopTextInput(win);
}

HL_PRIM bool HL_NAME(win_text_input_active)( SDL_Window *win ) {
	return SDL_TextInputActive(win);
}

// x/y/w/h in window pixels; SDL expects window coordinates
HL_PRIM void HL_NAME(win_set_text_input_area)( SDL_Window *win, int x, int y, int w, int h, int cursor ) {
	float d = SDL_GetWindowPixelDensity(win);
	SDL_Rect r;
	if( d <= 0 ) d = 1;
#ifdef HL_IOS
	{
		int sx, sy, sw, sh;
		hl_ios_safe_rect(win, &sx, &sy, &sw, &sh, NULL);
		x += sx;
		y += sy;
		// SDL slides the view up until this rect's bottom meets the keyboard's top. The rect is
		// the line of text: some more, so the field's own border and a gap clear it too.
		h += (int)(16 * d);
		// An app that moves clear of the keyboard itself asks for no sliding: SDL does none for a
		// rect without a height, which it uses for nothing else on iOS.
		if( !SDL_GetHintBoolean("HL_IOS_KEYBOARD_SLIDE", true) ) h = 0;
	}
#endif
	r.x = (int)(x / d);
	r.y = (int)(y / d);
	r.w = (int)(w / d);
	r.h = (int)(h / d);
	SDL_SetTextInputArea(win, &r, (int)(cursor / d));
}

// test only: the strdup'd text is leaked on purpose
HL_PRIM bool HL_NAME(debug_push_text_event)( bool editing, vbyte *text, int start, int length ) {
	SDL_Event e;
	SDL_Window **windows = SDL_GetWindows(NULL);
	SDL_WindowID wid = (windows && windows[0]) ? SDL_GetWindowID(windows[0]) : 0;
	if( windows ) SDL_free(windows);
	SDL_zero(e);
	if( editing ) {
		e.type = SDL_EVENT_TEXT_EDITING;
		e.edit.windowID = wid;
		e.edit.text = SDL_strdup((const char*)text);
		e.edit.start = start;
		e.edit.length = length;
	} else {
		e.type = SDL_EVENT_TEXT_INPUT;
		e.text.windowID = wid;
		e.text.text = SDL_strdup((const char*)text);
	}
	return SDL_PushEvent(&e);
}

// SDL2 compat: start input for all windows
HL_PRIM void HL_NAME(text_input)( bool enable ) {
	SDL_Window **windows;
	// First, enable text events
	SDL_SetEventEnabled(SDL_EVENT_TEXT_INPUT, true );
	SDL_SetEventEnabled(SDL_EVENT_TEXT_EDITING, true);
	windows = SDL_GetWindows(NULL);
	if (windows) {
		int i;
		for (i = 0; windows[i]; ++i) {
			if( enable )
				SDL_StartTextInput(windows[i]);
			else
				SDL_StopTextInput(windows[i]);

		}
		SDL_free(windows);
	}
}


// SDL2 compat: We need to internally store relative mouse mode state
static bool relative_mouse_mode = false;

HL_PRIM int HL_NAME(set_relative_mouse_mode)( bool enable) {
	int retval = 0;
	SDL_Window **windows = SDL_GetWindows(NULL);
	if (windows) {
		int i;
		for (i = 0; windows[i]; ++i) {
			if (!SDL_SetWindowRelativeMouseMode(windows[i], enable)) {
				retval = -1;
			}
		}
		SDL_free(windows);
	}
	if (retval == 0) {
		relative_mouse_mode = enable;
	}
	return retval;
}

HL_PRIM bool HL_NAME(get_relative_mouse_mode)() {
	return relative_mouse_mode;
}

HL_PRIM int HL_NAME(capture_mouse)(bool enable) {
	return SDL_CaptureMouse(enable);
}

HL_PRIM int HL_NAME(warp_mouse_global)(int x, int y) {
	return SDL_WarpMouseGlobal(x, y);
}

HL_PRIM void HL_NAME(warp_mouse_in_window)(SDL_Window* window, int x, int y) {
	float d = win_density(window);
	SDL_WarpMouseInWindow(window, x / d, y / d);
}

// SDL2 compat: Check emulated `SDL_HINT_GRAB_KEYBOARD` hint
HL_PRIM void HL_NAME(set_window_grab)(SDL_Window* window, bool grabbed) {
	if( hint_window_grab_keyboard )
		SDL_SetWindowKeyboardGrab(window, grabbed);
	SDL_SetWindowMouseGrab(window, grabbed);
}

// SDL2 compat: We only need to check for mouse grab since that's always obtained.
HL_PRIM bool HL_NAME(get_window_grab)(SDL_Window* window) {
	return SDL_GetWindowMouseGrab(window);
}

// SDL2 compat:
HL_PRIM int HL_NAME(get_global_mouse_state)(int* x, int* y) {
	float fx, fy;
	int retval = SDL_GetGlobalMouseState(&fx, &fy);
	*x = (int)fx;
	*y = (int)fy;
	return retval;
}

HL_PRIM const char *HL_NAME(detect_keyboard_layout)() {
	char q = SDL_GetKeyFromScancode(SDL_SCANCODE_Q, SDL_KMOD_NONE, false);
	char w = SDL_GetKeyFromScancode(SDL_SCANCODE_W, SDL_KMOD_NONE, false);
	char y = SDL_GetKeyFromScancode(SDL_SCANCODE_Y, SDL_KMOD_NONE, false);

	if (q == 'q' && w == 'w' && y == 'y') return "qwerty";
	if (q == 'a' && w == 'z' && y == 'y') return "azerty";
	if (q == 'q' && w == 'w' && y == 'z') return "qwertz";
	if (q == 'q' && w == 'z' && y == 'y') return "qzerty";
	return "unknown";
}

#define TWIN _ABSTRACT(sdl_window)
DEFINE_PRIM(_BOOL, init_once, _NO_ARG);
DEFINE_PRIM(_VOID, gl_options, _I32 _I32 _I32 _I32 _I32 _I32);
DEFINE_PRIM(_BOOL, event_loop, _DYN );
DEFINE_PRIM(_I32, event_poll, _STRUCT );
DEFINE_PRIM(_VOID, quit, _NO_ARG);
DEFINE_PRIM(_VOID, delay, _I32);
DEFINE_PRIM(_I32, get_screen_width, _NO_ARG);
DEFINE_PRIM(_I32, get_screen_height, _NO_ARG);
DEFINE_PRIM(_I32, get_screen_width_of_window, TWIN);
DEFINE_PRIM(_I32, get_screen_height_of_window, TWIN);
DEFINE_PRIM(_I32, get_framerate, TWIN);
DEFINE_PRIM(_VOID, message_box, _BYTES _BYTES _BOOL);
DEFINE_PRIM(_VOID, set_vsync, _BOOL);
DEFINE_PRIM(_BOOL, detect_win32, _NO_ARG);
DEFINE_PRIM(_VOID, text_input, _BOOL);
DEFINE_PRIM(_VOID, win_start_text_input, TWIN);
DEFINE_PRIM(_VOID, win_start_text_input_ex, TWIN _I32 _I32 _I32 _I32);
DEFINE_PRIM(_VOID, win_stop_text_input, TWIN);
DEFINE_PRIM(_BOOL, win_text_input_active, TWIN);
DEFINE_PRIM(_VOID, win_set_text_input_area, TWIN _I32 _I32 _I32 _I32 _I32);
DEFINE_PRIM(_BOOL, debug_push_text_event, _BOOL _BYTES _I32 _I32);
DEFINE_PRIM(_I32, set_relative_mouse_mode, _BOOL);
DEFINE_PRIM(_BOOL, get_relative_mouse_mode, _NO_ARG);
DEFINE_PRIM(_I32, capture_mouse, _BOOL);
DEFINE_PRIM(_I32, warp_mouse_global, _I32 _I32);
DEFINE_PRIM(_VOID, warp_mouse_in_window, TWIN _I32 _I32);
DEFINE_PRIM(_VOID, set_window_grab, TWIN _BOOL);
DEFINE_PRIM(_BOOL, get_window_grab, TWIN);
DEFINE_PRIM(_I32, get_global_mouse_state, _REF(_I32) _REF(_I32));
DEFINE_PRIM(_BYTES, detect_keyboard_layout, _NO_ARG);
DEFINE_PRIM(_BOOL, hint_value, _BYTES _BYTES);

// Window

#define HL_WINDOW_NO_ACTIVATE 0x08000000

HL_PRIM SDL_Window *HL_NAME(win_create_ex)(int x, int y, int width, int height, int sdlFlags) {
	bool background = (sdlFlags & HL_WINDOW_NO_ACTIVATE) != 0 && (sdlFlags & SDL_WINDOW_HIDDEN) == 0;
	sdlFlags &= ~HL_WINDOW_NO_ACTIVATE;
	// force window to match device resolution on mobile
	if ((sdlFlags & (
#ifdef HL_MAC
		SDL_WINDOW_METAL |
#endif
		SDL_WINDOW_VULKAN )) == 0) {
		sdlFlags |= SDL_WINDOW_OPENGL;
	}

#ifndef HL_WIN
	char *prevActivate = NULL;
	if( background ) {
		const char *h = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
		prevActivate = h ? SDL_strdup(h) : NULL;
		SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
	}
#endif

#ifdef	HL_MOBILE
#	ifdef HL_IOS
	// As on a Mac below: without it the screen gets one pixel per point, stretched 2x or 3x.
	sdlFlags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	// Not borderless: to SDL that is a window with no status bar (the clock and the battery).
#	else
	sdlFlags |= SDL_WINDOW_BORDERLESS;
#	endif
	SDL_Window* win = SDL_CreateWindow("", width, height, sdlFlags);
#else
#	ifdef HL_WIN
	if( background )
		sdlFlags |= SDL_WINDOW_HIDDEN;
#	endif
	SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "");
	SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
	SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
	SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
	SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
	if( sdlFlags & SDL_WINDOW_OPENGL )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_VULKAN )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_BORDERLESS )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_FULLSCREEN )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_HIDDEN )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_RESIZABLE )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_MINIMIZED )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MINIMIZED_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_MAXIMIZED )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MAXIMIZED_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_MOUSE_FOCUS )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MOUSE_GRABBED_BOOLEAN, true);
#ifdef HL_MAC
	// Always on a Mac: without it a Retina display gets a framebuffer of one pixel per point,
	// stretched to twice the size - everything drawn soft. width and height stay in points here
	// (the window is as large on screen either way); every size after creation is in pixels.
	sdlFlags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
	if( sdlFlags & SDL_WINDOW_HIGH_PIXEL_DENSITY )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_ALWAYS_ON_TOP )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_ALWAYS_ON_TOP_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_UTILITY )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_UTILITY_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_TOOLTIP )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_TOOLTIP_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_POPUP_MENU )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MENU_BOOLEAN, true);
	if( sdlFlags & SDL_WINDOW_MODAL )
		SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MODAL_BOOLEAN, true);

	SDL_Window* win = SDL_CreateWindowWithProperties(props);
	SDL_DestroyProperties(props);

#endif
#ifndef HL_WIN
	if( background ) {
		SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, prevActivate);
		SDL_free(prevActivate);
	}
#endif
#	ifdef HL_WIN
#	ifndef HL_MOBILE
	if( background ) {
		HWND wnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
		HWND fg = GetForegroundWindow();
		SDL_SetBooleanProperty(SDL_GetWindowProperties(win), "hl.background", true);
		SetWindowPos(wnd, fg ? fg : HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
		SDL_StartTextInput(win);
		return win;
	}
#	endif
	// force window to show even if the debugger force process windows to be hidden
	if( (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) == 0 ) {
		SDL_HideWindow(win);
		SDL_ShowWindow(win);
	}
	SDL_RaiseWindow(win); // better first focus lost behavior
#	endif

	// SDL2 compat
	SDL_StartTextInput(win);
	return win;
}

HL_PRIM SDL_Window *HL_NAME(win_create)(int width, int height) {
	return HL_NAME(win_create_ex)(SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, 0);
}

HL_PRIM SDL_GLContext HL_NAME(win_get_glcontext)(SDL_Window *win) {
	return SDL_GL_CreateContext(win);
}

HL_PRIM bool HL_NAME(win_set_fullscreen)(SDL_Window *win, int mode) {
#ifdef HL_WIN
	SDL_PropertiesID props = SDL_GetWindowProperties(win);
	HWND wnd = (HWND)SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
	wsave_pos *save = (wsave_pos*)SDL_GetPointerProperty(props, "save", NULL);
	if( save && mode != 2 ) {
		// exit borderless
		SetWindowLong(wnd, GWL_STYLE, save->style);
		SetWindowPos(wnd, NULL, save->x, save->y, save->w, save->h, 0);
		SDL_SetWindowSize(win, save->w, save->h);
		free(save);
		SDL_SetPointerProperty(props, "save", NULL);
		save = NULL;
	}
#endif

	switch( mode ) {
	case 0: // WINDOWED
		return SDL_SetWindowFullscreen(win, false);

	case 1: { // FULLSCREEN
		// Rebuild mode from the current display to avoid stale monitor config
		SDL_DisplayID display = SDL_GetDisplayForWindow(win);
		const SDL_DisplayMode *fs_mode = SDL_GetDesktopDisplayMode(display);
		if( fs_mode != NULL )
			SDL_SetWindowFullscreenMode(win, fs_mode);
		return SDL_SetWindowFullscreen(win, true);
	}

	case 2: // BORDERLESS
#ifdef HL_WIN
	{
		if( save != NULL )
			return true;
		if( !SDL_SetWindowFullscreen(win, false) )
			return false;
		HMONITOR hmon = MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST);
		MONITORINFO mi = { sizeof(mi) };
		RECT r;
		if( !GetMonitorInfo(hmon, &mi) )
			return false;
		GetWindowRect(wnd,&r);
		save = (wsave_pos*)malloc(sizeof(wsave_pos));
		save->x = r.left;
		save->y = r.top;
		save->w = r.right - r.left;
		save->h = r.bottom - r.top;
		save->style = GetWindowLong(wnd, GWL_STYLE);
		SDL_SetPointerProperty(props, "save", save);
		SetWindowLong(wnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
		// prevent opengl driver to use exclusive mode !
		SetWindowPos(wnd, NULL, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top + 2, 0);
		return true;
	}
#else
		SDL_SetWindowFullscreenMode(win, NULL);
		return SDL_SetWindowFullscreen(win, true);
#endif
	}
	return false;
}

HL_PRIM bool HL_NAME(win_set_display_mode)(SDL_Window *win, int width, int height, int framerate) {
	SDL_DisplayMode mode;
	SDL_DisplayID display = SDL_GetDisplayForWindow(win);
	if( SDL_GetClosestFullscreenDisplayMode( display, width, height, framerate, true, &mode ) )
	{
		return SDL_SetWindowFullscreenMode(win, &mode);
	}
	return false;
 }

HL_PRIM int HL_NAME(win_display_handle)(SDL_Window *win) {
	return SDL_GetDisplayForWindow(win);
}

HL_PRIM void HL_NAME(win_set_title)(SDL_Window *win, vbyte *title) {
	SDL_SetWindowTitle(win, (char*)title);
}

HL_PRIM void HL_NAME(win_set_icon)(SDL_Window *win, SDL_Surface *s) {
	SDL_SetWindowIcon(win, s);
}

HL_PRIM void HL_NAME(win_set_position)(SDL_Window *win, int x, int y) {
	SDL_SetWindowPosition(win, x, y);
}

HL_PRIM void HL_NAME(win_get_position)(SDL_Window *win, int *x, int *y) {
	SDL_GetWindowPosition(win, x, y);
}

HL_PRIM void HL_NAME(win_set_size)(SDL_Window *win, int width, int height) {
	SDL_WindowFlags flags = SDL_GetWindowFlags(win);
	if( flags & SDL_WINDOW_MAXIMIZED ) {
		SDL_RestoreWindow(win);
	}
	float d = win_density(win);
	SDL_SetWindowSize(win, (int)(width / d), (int)(height / d));
}

HL_PRIM void HL_NAME(win_set_min_size)(SDL_Window *win, int width, int height) {
	float d = win_density(win);
	SDL_SetWindowMinimumSize(win, (int)(width / d), (int)(height / d));
}

HL_PRIM void HL_NAME(win_set_max_size)(SDL_Window *win, int width, int height) {
	float d = win_density(win);
	SDL_SetWindowMaximumSize(win, (int)(width / d), (int)(height / d));
}

HL_PRIM void HL_NAME(win_set_maximized)(SDL_Window* win, bool maximize) {
#ifdef HL_WIN
	HWND wnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
	HWND fg = GetForegroundWindow();
	bool inactive = SDL_GetBooleanProperty(SDL_GetWindowProperties(win), "hl.background", false) && fg && fg != wnd;
	LONG exStyle = GetWindowLong(wnd, GWL_EXSTYLE);
	if( inactive )
		SetWindowLong(wnd, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE);
#endif
	if (maximize) {
		SDL_MaximizeWindow(win);
	} else {
		SDL_RestoreWindow(win);
	}
#ifdef HL_WIN
	if( inactive ) {
		SetWindowLong(wnd, GWL_EXSTYLE, exStyle);
		if( GetForegroundWindow() == wnd )
			SetForegroundWindow(fg);
		SetWindowPos(wnd, fg, 0, 0, 0, 0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
	}
#endif
}

HL_PRIM bool HL_NAME(win_maximized)(SDL_Window* win) {
	SDL_WindowFlags flags = SDL_GetWindowFlags(win);
	return (flags & SDL_WINDOW_MAXIMIZED) != 0;
}

HL_PRIM void HL_NAME(win_get_size)(SDL_Window *win, int *width, int *height) {
#ifdef HL_IOS
	// what Heaps takes for the window is the safe area: see ios_safe_area.h
	int sx, sy, sw, sh;
	hl_ios_safe_rect(win, &sx, &sy, &sw, &sh, NULL);
	if( width ) *width = sw;
	if( height ) *height = sh;
#else
	SDL_GetWindowSizeInPixels(win, width, height);
#endif
}

HL_PRIM void HL_NAME(win_get_min_size)(SDL_Window *win, int *width, int *height) {
	float d = win_density(win);
	SDL_GetWindowMinimumSize(win, width, height);
	if( width ) *width = (int)(*width * d);
	if( height ) *height = (int)(*height * d);
}

HL_PRIM void HL_NAME(win_get_max_size)(SDL_Window *win, int *width, int *height) {
	float d = win_density(win);
	SDL_GetWindowMaximumSize(win, width, height);
	if( width ) *width = (int)(*width * d);
	if( height ) *height = (int)(*height * d);
}

HL_PRIM double HL_NAME(win_get_display_scale)(SDL_Window *win) {
	return (double)SDL_GetWindowDisplayScale(win);
}

HL_PRIM double HL_NAME(win_get_opacity)(SDL_Window *win) {
	return SDL_GetWindowOpacity(win);
}

HL_PRIM bool HL_NAME(win_set_opacity)(SDL_Window *win, double opacity) {
	return SDL_SetWindowOpacity(win, (float)opacity);
}

HL_PRIM void HL_NAME(win_resize)(SDL_Window *win, int mode) {
	switch( mode ) {
	case 0:
		SDL_MaximizeWindow(win);
		break;
	case 1:
		SDL_MinimizeWindow(win);
		break;
	case 2:
		SDL_RestoreWindow(win);
		break;
	case 3:
		SDL_ShowWindow(win);
		break;
	case 4:
		SDL_HideWindow(win);
		break;
	default:
		break;
	}
}

HL_PRIM void HL_NAME(win_raise)(SDL_Window *win) {
	SDL_RaiseWindow(win);
}


HL_PRIM void HL_NAME(win_swap_window)(SDL_Window *win) {
#if defined(HL_IOS) || defined(HL_TVOS)
	// SDL3: the view's buffers are window properties (SDL2's SDL_SysWMinfo is gone)
	SDL_PropertiesID props = SDL_GetWindowProperties(win);
	glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_UIKIT_OPENGL_FRAMEBUFFER_NUMBER, 0));
	glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_UIKIT_OPENGL_RENDERBUFFER_NUMBER, 0));
#endif
	SDL_GL_SwapWindow(win);
}

HL_PRIM void HL_NAME(win_render_to)(SDL_Window *win, SDL_GLContext gl) {
	SDL_GL_MakeCurrent(win, gl);
}

HL_PRIM int HL_NAME(win_get_id)(SDL_Window *window) {
	return SDL_GetWindowID(window);
}

HL_PRIM void HL_NAME(win_destroy)(SDL_Window *win, SDL_GLContext gl) {
	SDL_DestroyWindow(win);
	SDL_GL_DestroyContext(gl);
}

#define TGL _ABSTRACT(sdl_gl)
DEFINE_PRIM(TWIN, win_create_ex, _I32 _I32 _I32 _I32 _I32);
DEFINE_PRIM(TWIN, win_create, _I32 _I32);
DEFINE_PRIM(TGL, win_get_glcontext, TWIN);
DEFINE_PRIM(_BOOL, win_set_fullscreen, TWIN _I32);
DEFINE_PRIM(_BOOL, win_set_display_mode, TWIN _I32 _I32 _I32);
DEFINE_PRIM(_I32, win_display_handle, TWIN);
DEFINE_PRIM(_VOID, win_resize, TWIN _I32);
DEFINE_PRIM(_VOID, win_raise, TWIN);
DEFINE_PRIM(_VOID, win_set_title, TWIN _BYTES);
DEFINE_PRIM(_VOID, win_set_icon, TWIN _SURF);
DEFINE_PRIM(_VOID, win_set_position, TWIN _I32 _I32);
DEFINE_PRIM(_VOID, win_get_position, TWIN _REF(_I32) _REF(_I32));
DEFINE_PRIM(_VOID, win_set_size, TWIN _I32 _I32);
DEFINE_PRIM(_VOID, win_set_min_size, TWIN _I32 _I32);
DEFINE_PRIM(_VOID, win_set_max_size, TWIN _I32 _I32);
DEFINE_PRIM(_VOID, win_set_maximized, TWIN _BOOL);
DEFINE_PRIM(_BOOL, win_maximized, TWIN);
DEFINE_PRIM(_VOID, win_get_size, TWIN _REF(_I32) _REF(_I32));
DEFINE_PRIM(_VOID, win_get_min_size, TWIN _REF(_I32) _REF(_I32));
DEFINE_PRIM(_VOID, win_get_max_size, TWIN _REF(_I32) _REF(_I32));
DEFINE_PRIM(_F64, win_get_display_scale, TWIN);
DEFINE_PRIM(_F64, win_get_opacity, TWIN);
DEFINE_PRIM(_BOOL, win_set_opacity, TWIN _F64);
DEFINE_PRIM(_VOID, win_swap_window, TWIN);
DEFINE_PRIM(_VOID, win_render_to, TWIN TGL);
DEFINE_PRIM(_VOID, win_destroy, TWIN TGL);
DEFINE_PRIM(_I32, win_get_id, TWIN);

HL_PRIM varray *HL_NAME(vk_get_instance_extensions)() {
	Uint32 count = 0;
	char const * const *names = SDL_Vulkan_GetInstanceExtensions(&count);
	if( !names ) return NULL;
	varray *arr = hl_alloc_array(&hlt_bytes, count);
	for(Uint32 i=0;i<count;i++)
		hl_aptr(arr,vbyte*)[i] = (vbyte*)names[i];
	return arr;
}

DEFINE_PRIM(_ARR, vk_get_instance_extensions, _NO_ARG);

#ifdef HL_64
HL_PRIM VkSurfaceKHR HL_NAME(win_vk_create_surface)( SDL_Window *win, VkInstance instance ) {
	VkSurfaceKHR surface;
	if( !SDL_Vulkan_CreateSurface(win, instance, NULL, &surface) )
		return NULL;
	return surface;
}

DEFINE_PRIM(_ABSTRACT(vk_surface), win_vk_create_surface, TWIN _ABSTRACT(vk_instance));
#endif

// game controller

HL_PRIM int HL_NAME(gctrl_count)() {
	int count;
	SDL_JoystickID *sticks = SDL_GetJoysticks(&count);
	SDL_free(sticks);
	return count;
}

HL_PRIM SDL_Gamepad *HL_NAME(gctrl_open)(SDL_JoystickID id) {
	return SDL_OpenGamepad(id);
}

HL_PRIM void HL_NAME(gctrl_close)(SDL_Gamepad *controller) {
	SDL_CloseGamepad(controller);
}

HL_PRIM int HL_NAME(gctrl_get_axis)(SDL_Gamepad *controller, int axisIdx ){
	return SDL_GetGamepadAxis(controller, axisIdx);
}

HL_PRIM bool HL_NAME(gctrl_get_button)(SDL_Gamepad *controller, int btnIdx) {
	return SDL_GetGamepadButton(controller, btnIdx) == 1;
}

HL_PRIM int HL_NAME(gctrl_get_id)(SDL_Gamepad *controller) {
	return SDL_GetGamepadID( controller );
}

HL_PRIM vbyte *HL_NAME(gctrl_get_name)(SDL_Gamepad *controller) {
	return (vbyte*) SDL_GetGamepadName(controller);
}

#define TGCTRL _ABSTRACT(sdl_gamecontroller)
DEFINE_PRIM(_I32, gctrl_count, _NO_ARG);
DEFINE_PRIM(TGCTRL, gctrl_open, _I32);
DEFINE_PRIM(_VOID, gctrl_close, TGCTRL);
DEFINE_PRIM(_I32, gctrl_get_axis, TGCTRL _I32);
DEFINE_PRIM(_BOOL, gctrl_get_button, TGCTRL _I32);
DEFINE_PRIM(_I32, gctrl_get_id, TGCTRL);
DEFINE_PRIM(_BYTES, gctrl_get_name, TGCTRL);

HL_PRIM SDL_Haptic *HL_NAME(haptic_open)(SDL_Gamepad *controller) {
	return SDL_OpenHapticFromJoystick(SDL_GetGamepadJoystick(controller));
}

HL_PRIM void HL_NAME(haptic_close)(SDL_Haptic *haptic) {
	SDL_CloseHaptic(haptic);
}

HL_PRIM int HL_NAME(haptic_rumble_init)(SDL_Haptic *haptic) {
	return SDL_InitHapticRumble(haptic);
}

HL_PRIM int HL_NAME(haptic_rumble_play)(SDL_Haptic *haptic, double strength, int length) {
	return SDL_PlayHapticRumble(haptic, (float)strength, length);
}
#define THAPTIC _ABSTRACT(sdl_haptic)
DEFINE_PRIM(THAPTIC, haptic_open, TGCTRL);
DEFINE_PRIM(_VOID, haptic_close, THAPTIC);
DEFINE_PRIM(_I32, haptic_rumble_init, THAPTIC);
DEFINE_PRIM(_I32, haptic_rumble_play, THAPTIC _F64 _I32);

// joystick

HL_PRIM int HL_NAME(joy_count)() {
	int count;
	SDL_JoystickID *sticks = SDL_GetJoysticks(&count);
	SDL_free(sticks);
	return count;
}

HL_PRIM SDL_Joystick *HL_NAME(joy_open)(int idx) {
	return SDL_OpenJoystick(idx);
}

HL_PRIM void HL_NAME(joy_close)(SDL_Joystick *joystick) {
	SDL_CloseJoystick(joystick);
}

HL_PRIM int HL_NAME(joy_get_axis)(SDL_Joystick *joystick, int axisIdx ){
	return SDL_GetJoystickAxis(joystick, axisIdx);
}

HL_PRIM int HL_NAME(joy_get_hat)(SDL_Joystick *joystick, int hatIdx ){
	return SDL_GetJoystickHat(joystick, hatIdx);
}

HL_PRIM bool HL_NAME(joy_get_button)(SDL_Joystick *joystick, int btnIdx) {
	return SDL_GetJoystickButton(joystick, btnIdx) == 1;
}

HL_PRIM int HL_NAME(joy_get_id)(SDL_Joystick *joystick) {
	return SDL_GetJoystickID(joystick);
}

HL_PRIM vbyte *HL_NAME(joy_get_name)(SDL_Joystick *joystick) {
	return (vbyte*) SDL_GetJoystickName(joystick);
}

#define TJOY _ABSTRACT(sdl_joystick)
DEFINE_PRIM(_I32, joy_count, _NO_ARG);
DEFINE_PRIM(TJOY, joy_open, _I32);
DEFINE_PRIM(_VOID, joy_close, TJOY);
DEFINE_PRIM(_I32, joy_get_axis, TJOY _I32);
DEFINE_PRIM(_I32, joy_get_hat, TJOY _I32);
DEFINE_PRIM(_BOOL, joy_get_button, TJOY _I32);
DEFINE_PRIM(_I32, joy_get_id, TJOY);
DEFINE_PRIM(_BYTES, joy_get_name, TJOY);


// SDL3 Joystick API
HL_PRIM varray *HL_NAME(get_joysticks)() {
	int count;
	SDL_JoystickID *sticks = SDL_GetJoysticks( &count );
	varray *result = hl_alloc_array(&hlt_i32, count);
	SDL_JoystickID *idx = hl_aptr(result,SDL_JoystickID);
	for( int i = 0; i < count; i++ )
		idx[i] = sticks[i];
	SDL_free(sticks);
	return result;
}

DEFINE_PRIM(_ARR, get_joysticks, _NO_ARG );

// surface


HL_PRIM SDL_Surface *HL_NAME(surface_from)( vbyte *ptr, int width, int height, int depth, int pitch, int rmask, int gmask, int bmask, int amask ) {
	return SDL_CreateSurfaceFrom(width, height, SDL_GetPixelFormatForMasks(depth, rmask, gmask, bmask, amask), ptr, pitch);
}

HL_PRIM void HL_NAME(free_surface)( SDL_Surface *s ) {
	SDL_DestroySurface(s);
}

DEFINE_PRIM(_SURF, surface_from, _BYTES _I32 _I32 _I32 _I32 _I32 _I32 _I32 _I32);
DEFINE_PRIM(_VOID, free_surface, _SURF);

// cursor

HL_PRIM void HL_NAME(show_cursor)( bool b ) {
	if( b )
		SDL_ShowCursor();
	else
		SDL_HideCursor();
}

HL_PRIM bool HL_NAME(is_cursor_visible)() {
	return SDL_CursorVisible();
}

HL_PRIM SDL_Cursor *HL_NAME(cursor_create)( SDL_Surface *s, int hotX, int hotY ) {
	return SDL_CreateColorCursor(s,hotX,hotY);
}

HL_PRIM SDL_Cursor *HL_NAME(cursor_create_system)( int kind ) {
	return SDL_CreateSystemCursor(kind);
}

HL_PRIM void HL_NAME(free_cursor)( SDL_Cursor *c ) {
	SDL_DestroyCursor(c);
}

HL_PRIM void HL_NAME(set_cursor)( SDL_Cursor *c ) {
	SDL_SetCursor(c);
}

HL_PRIM bool HL_NAME(set_clipboard_text)(char* text) {
	return SDL_SetClipboardText(text);
}

HL_PRIM char* HL_NAME(get_clipboard_text)() {
	char* chr = SDL_GetClipboardText();
	if (chr == NULL)
		return NULL;
	vbyte* bytes = hl_copy_bytes(chr, (int) strlen(chr) + 1);
	SDL_free(chr);
	return bytes;
}

HL_PRIM void HL_NAME(set_drag_and_drop_enabled)( bool enabled ) {
	SDL_SetEventEnabled(SDL_EVENT_DROP_FILE, enabled );
}

HL_PRIM bool HL_NAME(get_drag_and_drop_enabled)() {
	return SDL_EventEnabled(SDL_EVENT_DROP_FILE);
}

HL_PRIM varray* HL_NAME(get_displays)() {
	int n;
	SDL_DisplayID *displays = SDL_GetDisplays(&n);
	varray* arr = hl_alloc_array(&hlt_dynobj, n);

	for (int i = 0; i < n; i++) {
		vdynamic *obj = (vdynamic*) hl_alloc_dynobj();
		SDL_Rect rect;
		SDL_DisplayID display = displays[i];
		SDL_GetDisplayBounds(display, &rect);
		hl_dyn_seti(obj, hl_hash_utf8("right"), &hlt_i32, rect.x+rect.w);
		hl_dyn_seti(obj, hl_hash_utf8("bottom"), &hlt_i32, rect.y+rect.h);
		hl_dyn_seti(obj, hl_hash_utf8("left"), &hlt_i32, rect.x);
		hl_dyn_seti(obj, hl_hash_utf8("top"), &hlt_i32, rect.y);
		hl_dyn_seti(obj, hl_hash_utf8("handle"), &hlt_i32, display);
		const char *name = SDL_GetDisplayName(display);
		hl_dyn_setp(obj, hl_hash_utf8("name"), &hlt_bytes, hl_copy_bytes(name, (int) strlen(name)+1));
		hl_aptr(arr, vdynamic*)[i] = obj;
	}

	SDL_free( displays );
	return arr;
}

HL_PRIM varray* HL_NAME(get_display_modes)(int display_id) {
	SDL_DisplayMode **modes;
	int count;
	modes = SDL_GetFullscreenDisplayModes(display_id, &count);
	varray* arr = hl_alloc_array(&hlt_dynobj, count);

	for (int i = 0; i < count; i++) {
		SDL_DisplayMode *mode = modes[i];
		vdynamic *obj = (vdynamic*)hl_alloc_dynobj();
		hl_dyn_seti(obj, hl_hash_utf8("width"), &hlt_i32, mode->w);
		hl_dyn_seti(obj, hl_hash_utf8("height"), &hlt_i32, mode->h);
		hl_dyn_seti(obj, hl_hash_utf8("framerate"), &hlt_i32, mode->refresh_rate);
		hl_aptr(arr, vdynamic*)[i] = obj;
	}

	SDL_free(modes);
	return arr;
}

HL_PRIM vdynobj* HL_NAME(get_current_display_mode)(int display_id, bool registry) {
	const SDL_DisplayMode *mode;
	if(registry)
		mode = SDL_GetDesktopDisplayMode(display_id);
	else
		mode = SDL_GetCurrentDisplayMode(display_id);
	if (mode == NULL) {
		printf("can't find mode for %d\n", display_id);
		return NULL;
	}
	vdynamic* obj = (vdynamic*)hl_alloc_dynobj();
	hl_dyn_seti(obj, hl_hash_utf8("width"), &hlt_i32, mode->w);
	hl_dyn_seti(obj, hl_hash_utf8("height"), &hlt_i32, mode->h);
	hl_dyn_seti(obj, hl_hash_utf8("framerate"), &hlt_i32, mode->refresh_rate);
	return (vdynobj*) obj;
}

#define MAX_DEVICES 16
HL_PRIM varray *HL_NAME(get_devices)() {
	varray *a = hl_alloc_array(&hlt_bytes, MAX_DEVICES);
#	ifdef _WIN32
	int i=0;
	DISPLAY_DEVICE inf;
	inf.cb = sizeof(inf);
	while( i < MAX_DEVICES && EnumDisplayDevices(NULL,i,&inf,0) ) {
		hl_aptr(a,vbyte*)[i] = hl_copy_bytes((vbyte*)inf.DeviceString,((int)wcslen(inf.DeviceString) + 1)*2);
		i++;
	}
#	endif
	return a;
}

HL_PRIM vbyte* HL_NAME(get_error)() {
	return (vbyte*) SDL_GetError();
}

#define _CURSOR _ABSTRACT(sdl_cursor)
DEFINE_PRIM(_VOID, show_cursor, _BOOL);
DEFINE_PRIM(_BOOL, is_cursor_visible, _NO_ARG);
DEFINE_PRIM(_CURSOR, cursor_create, _SURF _I32 _I32);
DEFINE_PRIM(_CURSOR, cursor_create_system, _I32);
DEFINE_PRIM(_VOID, free_cursor, _CURSOR);
DEFINE_PRIM(_VOID, set_cursor, _CURSOR);
DEFINE_PRIM(_BOOL, set_clipboard_text, _BYTES);
DEFINE_PRIM(_BYTES, get_clipboard_text, _NO_ARG);
DEFINE_PRIM(_VOID, set_drag_and_drop_enabled, _BOOL);
DEFINE_PRIM(_BOOL, get_drag_and_drop_enabled, _NO_ARG);
DEFINE_PRIM(_ARR, get_displays, _NO_ARG);
DEFINE_PRIM(_ARR, get_display_modes, _I32);
DEFINE_PRIM(_DYN, get_current_display_mode, _I32 _BOOL);
DEFINE_PRIM(_ARR, get_devices, _NO_ARG);
DEFINE_PRIM(_BYTES, get_error, _NO_ARG);

// SDL Dialogs API
typedef struct {
	vclosure *closure;
	SDL_DialogFileFilter* filters;
	int filters_size;
} dialog_data;

static dialog_data* CreateFileDialogData( vclosure *callback, varray *filters ) {
	dialog_data *data = malloc( sizeof( dialog_data ) );
	data->closure = callback;
	hl_add_root(&data->closure);

	data->filters_size = filters ? filters->size : 0;

	if( data->filters_size > 0 ) {
		SDL_DialogFileFilter *sdl_filters = (SDL_DialogFileFilter *)malloc(sizeof( SDL_DialogFileFilter ) * filters->size );

		for(int i=0;i<data->filters_size;i++) {
			vdynamic *filter = hl_aptr(filters, vdynamic*)[i];
			const char *name = (const char*) hl_dyn_getp(filter,hl_hash_utf8("name"),&hlt_bytes);
			const char *pattern = (const char*) hl_dyn_getp(filter,hl_hash_utf8("pattern"),&hlt_bytes);

			sdl_filters[i].name = strdup(name);
			sdl_filters[i].pattern = strdup(pattern);
		}

		data->filters = sdl_filters;
	}
	else 
		data->filters = NULL;

	return data;
}

static void FileDialogCallback(void *userdata, const char* const *filelist, int filter) {
	// these callbacks may come via threads on some platforms
	bool on_unregistered_thread = !hl_get_thread();
	if( on_unregistered_thread ) {
		vdynamic *ctx;
		hl_register_thread(&ctx);
	}

	dialog_data *data = (dialog_data*)userdata;
	int count = 0;

	varray *array = NULL;
	if( filelist ) {
		const char * const *p = filelist;
		while(*p++)
			count++;

		array = hl_alloc_array(&hlt_bytes, count );
		vbyte **array_ptr = (vbyte **)hl_aptr(array, vbyte*);

		for(int i = 0; i < count; i++) {
			size_t len = strlen(filelist[i]) + 1; // Include the null terminator
			vbyte *bytes = hl_alloc_bytes( len );
			memcpy(bytes, filelist[i], len);
			array_ptr[i] = bytes;
		}
	}

	hl_call1( void, data->closure, varray*, array );
	hl_remove_root( &data->closure );

	for( int i=0; i<data->filters_size; i++) {
		free( data->filters[i].name );
		free( data->filters[i].pattern );
	}

	free( data->filters );
	free( data );

	if( on_unregistered_thread )
		hl_unregister_thread();
}

HL_PRIM void HL_NAME(show_open_file_dialog)( vclosure *callback, SDL_Window *window, varray *filters, vstring *default_location, bool allow_many ) {
	const char *location = default_location ? hl_to_utf8(default_location->bytes) : NULL;
	
	dialog_data *data = CreateFileDialogData( callback, filters );
	
	SDL_ShowOpenFileDialog( FileDialogCallback, data, window, data->filters, filters ? filters->size : 0, location, allow_many );
}

HL_PRIM void HL_NAME(show_open_folder_dialog)( vclosure *callback, SDL_Window *window, vstring *default_location, bool allow_many ) {
	const char *location = default_location ? hl_to_utf8(default_location->bytes) : NULL;
	
	dialog_data *data = CreateFileDialogData( callback, NULL );
	
	SDL_ShowOpenFolderDialog( FileDialogCallback, data, window, location, allow_many );
}

HL_PRIM void HL_NAME(show_save_file_dialog)( vclosure *callback, SDL_Window *window, varray *filters, vstring *default_location ) {
	const char *location = default_location ? hl_to_utf8(default_location->bytes) : NULL;
	
	dialog_data *data = CreateFileDialogData( callback, filters );

	SDL_ShowSaveFileDialog( FileDialogCallback, data, window, data->filters, filters ? filters->size : 0, location );
}

DEFINE_PRIM(_VOID, show_open_file_dialog, _FUN(_VOID, _ARR) TWIN _ARR _STRING _BOOL );
DEFINE_PRIM(_VOID, show_open_folder_dialog, _FUN(_VOID, _ARR) TWIN _STRING _BOOL );
DEFINE_PRIM(_VOID, show_save_file_dialog, _FUN(_VOID, _ARR) TWIN _ARR _STRING );
