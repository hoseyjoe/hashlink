/**
	A library that is only in the folder of the .hl file, not in one where
	the system looks by itself: run from another folder.
**/
@:hlNative("?beside_test")
private class BesideTest {
	public static function answer() : Int {
		return 0;
	}
}

class LibraryBeside {

	public static function main() {
		var answer = try BesideTest.answer() catch( e : Dynamic ) {
			Sys.println("library beside the .hl file FAILED ("+e+")");
			Sys.exit(1);
			0;
		}
		if( answer != 42 ) {
			Sys.println("library beside the .hl file FAILED (answered "+answer+")");
			Sys.exit(1);
		}
		Sys.println("library beside the .hl file ok");
	}

}
