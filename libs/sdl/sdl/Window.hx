package sdl;

typedef WinPtr = hl.Abstract<"sdl_window">;
private typedef GLContext = hl.Abstract<"sdl_gl">;
typedef DisplayHandle = Null<Int>;

enum abstract DisplayMode(Int) {
	var Windowed = 0;
	var Fullscreen = 1;
	var Borderless = 2;
}

/** The kind of text being typed (SDL_TextInputType), which a soft keyboard is set up for. **/
enum abstract TextInputType(Int) to Int {
	var Text = 0;
	var Name = 1;
	var Email = 2;
	var Username = 3;
	var Password = 4;
	var PasswordVisible = 5;
	var Number = 6;
	var NumberPassword = 7;
	var NumberPasswordVisible = 8;
}

/** What a soft keyboard capitalizes by itself (SDL_Capitalization). **/
enum abstract TextCapitalization(Int) to Int {
	var None = 0;
	var Sentences = 1;
	var Words = 2;
	var Letters = 3;
}

typedef DisplaySetting = {
	width : Int,
	height : Int,
	framerate : Int
}

@:hlNative("sdl")
class Window {

	static var windows : Array<Window> = [];

	public static inline var SDL_WINDOWPOS_UNDEFINED = 0x1FFF0000;
	public static inline var SDL_WINDOWPOS_CENTERED  = 0x2FFF0000;

	public static inline var SDL_WINDOW_FULLSCREEN         = 0x00000001;
	public static inline var SDL_WINDOW_OPENGL             = 0x00000002;
	public static inline var SDL_WINDOW_OCCLUDED           = 0x00000004;
	public static inline var SDL_WINDOW_HIDDEN             = 0x00000008;
	public static inline var SDL_WINDOW_BORDERLESS         = 0x00000010;
	public static inline var SDL_WINDOW_RESIZABLE          = 0x00000020;
	public static inline var SDL_WINDOW_MINIMIZED          = 0x00000040;
	public static inline var SDL_WINDOW_MAXIMIZED          = 0x00000080;
	public static inline var SDL_WINDOW_MOUSE_GRABBED      = 0x00000100;
	public static inline var SDL_WINDOW_INPUT_FOCUS        = 0x00000200;
	public static inline var SDL_WINDOW_MOUSE_FOCUS        = 0x00000400;
	public static inline var SDL_WINDOW_FOREIGN            = 0x00000800;
	public static inline var SDL_WINDOW_MODAL              = 0x00001000;
	public static inline var SDL_WINDOW_ALLOW_HIGHDPI      = 0x00002000;
	public static inline var SDL_WINDOW_MOUSE_CAPTURE      = 0x00004000;
	public static inline var SDL_WINDOW_ALWAYS_ON_TOP      = 0x00010000;
	public static inline var SDL_WINDOW_UTILITY            = 0x00020000;
	public static inline var SDL_WINDOW_TOOLTIP            = 0x00040000;
	public static inline var SDL_WINDOW_POPUP_MENU         = 0x00080000;
	public static inline var SDL_WINDOW_VULKAN             = 0x10000000;
	public static inline var SDL_WINDOW_METAL              = 0x20000000;

	// HL custom flags (reserved bits, not passed to SDL)
	public static inline var HL_WINDOW_NO_ACTIVATE         = 0x08000000;

	// SDL2 compatibility
	public static inline var SDL_WINDOW_SHOWN              = 0x00000004; // SDL2 compat
	public static inline var SDL_WINDOW_INPUT_GRABBED      = 0x00000100; // SDL2 compat
	public static inline var SDL_WINDOW_SKIP_TASKBAR       = 0x00020000; // SDL2 compat

	var win : WinPtr;
	var glctx : GLContext;
	var lastFrame : Float;
	public var id(get,never) : Int;
	public var title(default, set) : String;
	public var vsync(default, set) : Bool;
	public var width(get, never) : Int;
	public var height(get, never) : Int;
	public var minWidth(get, never) : Int;
	public var minHeight(get, never) : Int;
	public var maxWidth(get, never) : Int;
	public var maxHeight(get, never) : Int;
	public var x(get, never) : Int;
	public var y(get, never) : Int;
	public var displayMode(default, set) : DisplayMode;
	public var displaySetting : DisplaySetting;
	public var currentMonitor(get, default) : Int;
	public var visible(default, set) : Bool = true;
	public var opacity(get, set) : Float;
	public var grab(get, set) : Bool;

	public var displayScale(get, null) : Float;

	public function new( title : String, width : Int, height : Int, x : Int = SDL_WINDOWPOS_CENTERED, y : Int = SDL_WINDOWPOS_CENTERED, sdlFlags : Int = SDL_WINDOW_RESIZABLE ) {
		while( true ) {
			win = winCreateEx(x, y, width, height, sdlFlags);
			if( win == null ) throw "Failed to create window";
			if( sdlFlags & SDL_WINDOW_VULKAN != 0 ) break;
			glctx = winGetGLContext(win);
			if( glctx == null || !GL.init() || !testGL() ) {
				destroy();
				if( Sdl.onGlContextRetry() ) continue;
				Sdl.onGlContextError();
			}
			break;
		}
		this.title = title;
		windows.push(this);
		vsync = true;
	}

	function testGL() {
		try {

			var reg = ~/[0-9]+\.[0-9]+/;
			var v : String = GL.getParameter(GL.SHADING_LANGUAGE_VERSION);

			var glv : String = GL.getParameter(GL.VERSION);
			var isOpenGLES : Bool = ((glv!=null) && (glv.indexOf("ES") >= 0));

			var shaderVersion = 120;
			if (isOpenGLES) {
				if( reg.match(v) )
					shaderVersion = Std.int(Math.min( 100, Math.round( Std.parseFloat(reg.matched(0)) * 100 ) ));
			}
			else {
				shaderVersion = 130;
				if( reg.match(v) ) {
					var minVer = 150;
					shaderVersion = Math.round( Std.parseFloat(reg.matched(0)) * 100 );
					if( shaderVersion < minVer ) shaderVersion = minVer;
				}
			}

			var vertex = GL.createShader(GL.VERTEX_SHADER);
			GL.shaderSource(vertex, ["#version " + shaderVersion, "void main() { gl_Position = vec4(1.0); }"].join("\n"));
			GL.compileShader(vertex);
			if( GL.getShaderParameter(vertex, GL.COMPILE_STATUS) != 1 ) throw "Failed to compile VS ("+GL.getShaderInfoLog(vertex)+")";

			var fragment = GL.createShader(GL.FRAGMENT_SHADER);
			if (isOpenGLES)
				GL.shaderSource(fragment, ["#version " + shaderVersion, "lowp vec4 color; void main() { color = vec4(1.0); }"].join("\n"));
			else
				GL.shaderSource(fragment, ["#version " + shaderVersion, "out vec4 color; void main() { color = vec4(1.0); }"].join("\n"));
			GL.compileShader(fragment);
			if( GL.getShaderParameter(fragment, GL.COMPILE_STATUS) != 1 ) throw "Failed to compile FS ("+GL.getShaderInfoLog(fragment)+")";

			var p = GL.createProgram();
			GL.attachShader(p, vertex);
			GL.attachShader(p, fragment);
			GL.linkProgram(p);

			if( GL.getProgramParameter(p, GL.LINK_STATUS) != 1 ) throw "Failed to link ("+GL.getProgramInfoLog(p)+")";

			GL.deleteShader(vertex);
			GL.deleteShader(fragment);

		} catch( e : Dynamic ) {

			return false;
		}
		return true;
	}

	function set_title(name:String) {
		winSetTitle(win, @:privateAccess name.toUtf8());
		return title = name;
	}

	function set_displayMode(mode) {
		if( winSetFullscreen(win, mode) ) {
			displayMode = mode;
			if(mode == Fullscreen) {
				try @:privateAccess sdl.Window.winSetDisplayMode(win, displaySetting.width, displaySetting.height, displaySetting.framerate) catch(_) {}
			}
		}
		return displayMode;
	}

	function set_visible(b) {
		if( visible == b )
			return b;
		winResize(win, b ? 3 : 4);
		return visible = b;
	}

	public function setIcon(surface: Surface) {
		winSetIcon(win, surface);
	}

	public function resize( width : Int, height : Int ) {
		winSetSize(win, width, height);
	}

	public function setMinSize( width : Int, height : Int ) {
		winSetMinSize(win, width, height);
	}

	public function setMaxSize( width : Int, height : Int ) {
		winSetMaxSize(win, width, height);
	}

	public function setPosition( x : Int, y : Int ) {
		winSetPosition(win, x, y);
	}

	public function center() {
		setPosition(SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}

	public function raise() {
		winRaise( win );
	}

	public function warpMouse( x : Int, y : Int ) {
		warpMouseInWindow(win, x, y);
	}

	public function captureMouseEvents(enable: Bool) {
		captureMouse(enable);
	}

	function get_width() {
		var w = 0;
		winGetSize(win, w, null);
		return w;
	}

	function get_height() {
		var h = 0;
		winGetSize(win, null, h);
		return h;
	}

	function get_minWidth() {
		var w = 0;
		winGetMinSize(win, w, null);
		return w;
	}

	function get_minHeight() {
		var h = 0;
		winGetMinSize(win, null, h);
		return h;
	}

	function get_maxWidth() {
		var w = 0;
		winGetMaxSize(win, w, null);
		return w;
	}

	function get_maxHeight() {
		var h = 0;
		winGetMaxSize(win, null, h);
		return h;
	}

	function get_displayScale() : Float {
		return winGetDisplayScale(win);
	}

	@:hlNative("?sdl", "win_get_display_scale")
	static function winGetDisplayScale(win : WinPtr) : Float {
		return 0.0;
	}

	function get_x() {
		var x = 0;
		winGetPosition(win, x, null);
		return x;
	}

	function get_y() {
		var y = 0;
		winGetPosition(win, null, y);
		return y;
	}

	function get_currentMonitor() {
		return winDisplayHandle(win);
	}

	function set_vsync(v) {
		if( vsync == v ) return v;
		if( glctx != null ) setVsync(v);
		return vsync = v;
	}

	function get_opacity() {
		return winGetOpacity(win);
	}

	function set_opacity(v) {
		winSetOpacity(win, v);
		return v;
	}

	function get_grab() {
		return getWindowGrab(win);
	}

	function set_grab(v) {
		setWindowGrab(win, v);
		return v;
	}

	function get_id() {
		return winGetId(win);
	}

	/**
		Set the current window you will render to (in case of multiple windows)
	**/
	public function renderTo() {
		if( glctx != null ) winRenderTo(win, glctx);
	}

	public function present() {
		if( vsync && @:privateAccess Sdl.isWin32 ) {
			// NVIDIA OpenGL windows driver does implement vsync as an infinite loop, causing high CPU usage
			// make sure to sleep a bit here based on how much time we spent since the last frame
			var spent = haxe.Timer.stamp() - lastFrame;
			if( spent < 0.005 ) Sys.sleep(0.005 - spent);
		}
		winSwapWindow(win);
		lastFrame = haxe.Timer.stamp();
	}

	public function vkCreateSurface( instance : hl.Abstract<"vk_instance"> ) : hl.Abstract<"vk_surface"> {
		return winVkCreateSurface(win, instance);
	}

	public static function vkGetInstanceExtensions() : Array<String> {
		var names = vkGetInstanceExtensionsNative();
		if( names == null ) return null;
		return [for( i in 0...names.length ) @:privateAccess String.fromUTF8(names[i])];
	}

	public function destroy() {
		try winDestroy(win, glctx) catch( e : Dynamic ) {};
		win = null;
		glctx = null;
		windows.remove(this);
	}

	public function startTextInput() : Void {
		winStartTextInput(win);
	}

	/**
		Starts text input for a kind of text, which a soft keyboard is set up for: a password
		keyboard offers no suggestions, learns nothing and capitalizes nothing.
		`capitalization`, `autocorrect` and `multiline` left null are SDL's to choose; it derives
		capitalization from the type, but leaves autocorrect on for every type.
	**/
	public function startTextInputFor( type : TextInputType, ?capitalization : TextCapitalization, ?autocorrect : Bool, ?multiline : Bool ) : Void {
		if( hasStartTextInputEx ) {
			try {
				winStartTextInputEx(win, type, capitalization == null ? -1 : (capitalization : Int),
					autocorrect == null ? -1 : (autocorrect ? 1 : 0), multiline == null ? -1 : (multiline ? 1 : 0));
				return;
			} catch( e : Dynamic ) {
				// an sdl.hdll older than the native throws "Primitive or library is missing": plain text input, as before
				hasStartTextInputEx = false;
			}
		}
		winStartTextInput(win);
	}

	static var hasStartTextInputEx = true;

	public function stopTextInput() : Void {
		winStopTextInput(win);
	}

	public function isTextInputActive() : Bool {
		return winTextInputActive(win);
	}

	/** Rectangle and cursor offset in window pixels. */
	public function setTextInputArea( x : Int, y : Int, w : Int, h : Int, cursor : Int ) : Void {
		winSetTextInputArea(win, x, y, w, h, cursor);
	}

	@:hlNative("?sdl", "win_start_text_input")
	static function winStartTextInput( win : WinPtr ) {}

	@:hlNative("?sdl", "win_start_text_input_ex")
	static function winStartTextInputEx( win : WinPtr, type : Int, capitalization : Int, autocorrect : Int, multiline : Int ) {}

	@:hlNative("?sdl", "win_stop_text_input")
	static function winStopTextInput( win : WinPtr ) {}

	@:hlNative("?sdl", "win_text_input_active")
	static function winTextInputActive( win : WinPtr ) : Bool { return false; }

	@:hlNative("?sdl", "win_set_text_input_area")
	static function winSetTextInputArea( win : WinPtr, x : Int, y : Int, w : Int, h : Int, cursor : Int ) {}

	public function setMaximized(maximized: Bool) : Void {
		winSetMaximized(win, maximized);
	}

	@:hlNative("?sdl", "win_set_maximized")
	static function winSetMaximized( win : WinPtr, maximized : Bool ) {}

	public function isMaximized() {
		return winMaximized(win);
	}

	@:hlNative("?sdl", "win_maximized")
	static function winMaximized( win : WinPtr ) : Bool {
		return false;
	}

	public function maximize() {
		winResize(win, 0);
	}

	public function minimize() {
		winResize(win, 1);
	}

	public function restore() {
		winResize(win, 2);
	}

	static function winCreateEx( x : Int, y : Int, width : Int, height : Int, sdlFlags : Int ) : WinPtr {
		return null;
	}

	static function winCreate( width : Int, height : Int ) : WinPtr {
		return null;
	}

	static function winSetTitle( win : WinPtr, title : hl.Bytes ) {
	}

	@:hlNative("?sdl", "win_set_icon")
	static function winSetIcon(win : WinPtr, surface: Surface) {
	}

	static function winSetPosition( win : WinPtr, width : Int, height : Int ) : Void {
	}

	static function winGetPosition( win : WinPtr, width : hl.Ref<Int>, height : hl.Ref<Int> ) {
	}

	static function winGetGLContext( win : WinPtr ) : GLContext {
		return null;
	}

	static function winSwapWindow( win : WinPtr ) {
	}

	static function winSetFullscreen( win : WinPtr, mode : DisplayMode ) {
		return false;
	}

	@:hlNative("?sdl", "win_set_display_mode")
	static function winSetDisplayMode( win : WinPtr, width : Int, height : Int, framerate : Int ) {
		return false;
	}

	@:hlNative("?sdl", "win_display_handle")
	static function winDisplayHandle( win : WinPtr ) : Int {
		return 0;
	}

	@:hlNative("?sdl", "win_get_id")
	static function winGetId( win : WinPtr ) : Int {
		return 0;
	}

	static function winSetSize( win : WinPtr, width : Int, height : Int ) {
	}

	static function winResize( win : WinPtr, mode : Int ) {
	}

	static function winSetMinSize( win : WinPtr, width : Int, height : Int ) {
	}

	static function winSetMaxSize( win : WinPtr, width : Int, height : Int ) {
	}

	static function winGetSize( win : WinPtr, width : hl.Ref<Int>, height : hl.Ref<Int> ) {
	}

	static function winGetMinSize( win : WinPtr, width : hl.Ref<Int>, height : hl.Ref<Int> ) {
	}

	static function winGetMaxSize( win : WinPtr, width : hl.Ref<Int>, height : hl.Ref<Int> ) {
	}

	static function winGetOpacity( win : WinPtr ) : Float {
		return 0.0;
	}

	@:hlNative("?sdl", "win_raise")
	static function winRaise( win : WinPtr ) {
	}

	static function winSetOpacity( win : WinPtr, opacity : Float ) : Bool {
		return false;
	}

	static function winRenderTo( win : WinPtr, gl : GLContext ) {
	}

	static function winDestroy( win : WinPtr, gl : GLContext ) {
	}

	static function setVsync( b : Bool ) {
	}

	@:hlNative("?sdl", "win_vk_create_surface")
	static function winVkCreateSurface( win : WinPtr, instance : hl.Abstract<"vk_instance"> ) : hl.Abstract<"vk_surface"> {
		return null;
	}

	@:hlNative("?sdl", "vk_get_instance_extensions")
	static function vkGetInstanceExtensionsNative() : hl.NativeArray<hl.Bytes> {
		return null;
	}

	static function setWindowGrab( win : WinPtr, grab : Bool ) {
	}

	static function getWindowGrab( win : WinPtr ) : Bool {
		return false;
	}

	static function warpMouseInWindow( win : WinPtr, x : Int, y : Int ) : Void {
	}

	@:hlNative("?sdl", "capture_mouse")
	static function captureMouse(enable: Bool) {
		return 0;
	}
}
