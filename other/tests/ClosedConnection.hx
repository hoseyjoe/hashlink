/**
	A write to a connection that the other side has closed is an error the
	program can catch, and does not end it. On Apple's systems and Linux
	it would, by SIGPIPE, unless the socket says otherwise. On a Mac build
	it as HashLink/C: `hl` itself ignores that signal (main.c).
	    haxe -p other/tests --main ClosedConnection --hl closed.hl && hl closed.hl
**/
class ClosedConnection {

	static function writeUntilError( name : String, s : sys.net.Socket ) : Bool {
		s.setTimeout(5);
		for( i in 0...200 ) {
			try {
				s.output.writeString("hello");
				s.output.flush();
			} catch( e : Dynamic ) {
				Sys.println(name+" ok");
				return true;
			}
			Sys.sleep(0.01);
		}
		Sys.println(name+" FAILED (no error)");
		return false;
	}

	static function pair( server : sys.net.Socket ) {
		var client = new sys.net.Socket();
		client.connect(new sys.net.Host("127.0.0.1"), server.host().port);
		return { client : client, accepted : server.accept() };
	}

	static function main() {
		var server = new sys.net.Socket();
		server.bind(new sys.net.Host("127.0.0.1"), 0);
		server.listen(2);
		var a = pair(server);
		a.accepted.close();
		var ok = writeUntilError("a socket that connected", a.client);
		var b = pair(server);
		b.client.close();
		ok = writeUntilError("a socket that was accepted", b.accepted) && ok;
		Sys.println(ok ? "ClosedConnection: passed" : "ClosedConnection: FAILED");
		Sys.exit(ok ? 0 : 1);
	}

}
