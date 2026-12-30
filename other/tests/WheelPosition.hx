/**
	A mouse wheel event carries where the mouse is, as the other mouse
	events do, and the scroll amount only in wheelDelta. Needs the library
	of wheel_test.c, linked with SDL3. Opens no window.
**/
@:hlNative("wheel_test")
private class WheelTest {
	public static function push( scrollX : Float, scrollY : Float, mouseX : Float, mouseY : Float, flipped : Bool ) : Bool {
		return false;
	}
}

class WheelPosition {

	static var failed = false;

	static function check( name : String, scrollY : Float, flipped : Bool, delta : Int ) {
		if( !WheelTest.push(3, scrollY, 420, 137, flipped) ) {
			Sys.println(name+" FAILED (event not queued)");
			failed = true;
			return;
		}
		var got = null;
		sdl.Sdl.processEvents(function(e) {
			if( e.type == MouseWheel ) got = e.mouseX+","+e.mouseY+" by "+e.wheelDelta;
			return true;
		});
		var want = "420,137 by "+delta;
		if( got != want ) failed = true;
		Sys.println(name+(got == want ? " ok" : " FAILED (got "+got+", expected "+want+")"));
	}

	public static function main() {
		sdl.Sdl.init();
		check("wheel up", 2, false, 2);
		check("wheel down", -1, false, -1);
		check("wheel flipped", 2, true, -2);
		Sys.exit(failed ? 1 : 0);
	}

}
