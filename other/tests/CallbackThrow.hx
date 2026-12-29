/**
	Exceptions in closures that are called directly by native code.
	The native caller doesn't have to keep a frame pointer, so nothing
	can be assumed about the frame above the one that holds the trap.
**/
class CallbackThrow {

	static var errors = 0;
	static var caught = 0;

	static function check( name : String, expected : Int, ok : Bool ) {
		if( caught != expected || !ok ) {
			errors++;
			Sys.println(name+" FAILED (caught "+caught+", expected "+expected+")");
		} else
			Sys.println(name+" ok");
		caught = 0;
	}

	static function thrower( msg : String ) : Void {
		throw msg;
	}

	static function nested( msg : String ) {
		try thrower(msg) catch( e : Dynamic ) if( e == msg ) caught++;
	}

	static function sort2( cmp : Int -> Int -> Int ) {
		var b = new hl.Bytes(8);
		b.setI32(0, 2);
		b.setI32(4, 1);
		b.sortI32(0, 2, cmp);
		return b.getI32(0) == 1 && b.getI32(4) == 2;
	}

	public static function main() {
		var ok = sort2(function(x, y) {
			try throw "inside" catch( e : Dynamic ) if( e == "inside" ) caught++;
			return x - y;
		});
		check("caught in the callback", 1, ok);

		ok = sort2(function(x, y) {
			try thrower("called") catch( e : Dynamic ) if( e == "called" ) caught++;
			return x - y;
		});
		check("thrown by a function of the callback", 1, ok);

		ok = sort2(function(x, y) {
			nested("nested");
			return x - y;
		});
		check("caught by a function of the callback", 1, ok);

		ok = sort2(function(x, y) {
			try {
				try throw "first" catch( e : Dynamic ) { caught++; throw "second"; }
			} catch( e : Dynamic ) if( e == "second" ) caught++;
			return x - y;
		});
		check("thrown again in the callback", 2, ok);

		ok = false;
		try {
			sort2(function(x, y) {
				if( x != y ) throw "outside";
				return 0;
			});
		} catch( e : Dynamic ) {
			ok = e == "outside";
			caught++;
		}
		check("caught outside of the native call", 1, ok);

		ok = sort2(function(x, y) {
			var inner = sort2(function(x, y) {
				try throw "deep" catch( e : Dynamic ) if( e == "deep" ) caught++;
				return x - y;
			});
			try throw "inside" catch( e : Dynamic ) if( e == "inside" && inner ) caught++;
			return x - y;
		});
		check("caught in a callback of a callback", 2, ok);

		// many calls, floats and locals that must survive the catch
		var count = 100, calls = 0;
		var b = new hl.Bytes(count * 8);
		for( i in 0...count )
			b.setF64(i * 8, (i * 37) % count);
		b.sortF64(0, count, function(x, y) {
			var d = x - y;
			calls++;
			try throw d catch( e : Float ) if( e == d ) caught++;
			return d < 0 ? -1 : d > 0 ? 1 : 0;
		});
		ok = calls > 0;
		for( i in 0...count )
			if( b.getF64(i * 8) != i ) ok = false;
		check("caught on each call", calls, ok);

		if( errors > 0 ) Sys.exit(1);
		Sys.println("CallbackThrow: all passed");
	}

}
