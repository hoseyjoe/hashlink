import haxe.io.Bytes;
import haxe.io.BytesBuffer;

/**
	Binary columns (BLOB, VARBINARY, a `_bin` collation) read from a row stay what they were when the
	next row is fetched, and when the result set is gone. They used to point into the row's own buffer,
	which is freed by either.

	Needs no MySQL: a thread here answers as one.

	haxe -hl mysqlbinary.hl -cp other/tests -main MysqlBinary && hl mysqlbinary.hl
**/
class MysqlBinary {
	static inline var ROWS = 200;
	static inline var BINARY = 128;
	static inline var VAR_STRING = 253;
	static inline var BLOB = 252;

	static function main() {
		var server = new sys.net.Socket();
		server.bind(new sys.net.Host("127.0.0.1"), 0);
		server.listen(1);
		sys.thread.Thread.create(() -> serve(server));
		var cnx = sys.db.Mysql.connect({host: "127.0.0.1", port: server.host().port, user: "u", pass: ""});
		var rows = read(cnx);
		check(rows, "after the last row was fetched");
		// the result set is out of reach now: finalize it, and write over what it freed
		for (_ in 0...5) {
			hl.Gc.major();
			read(cnx);
		}
		check(rows, "after their result set was finalized");
		cnx.close();
		Sys.println("OK");
	}

	static function check(rows:Array<Dynamic>, when:String) {
		var bad = 0;
		for (i in 0...ROWS) {
			var r = rows[i];
			if (!same(r.bin, value(i)) || !same(r.blob, blob(i)) || !same(r.none, Bytes.alloc(0)) || r.nil != null || r.text != "text " + i) bad++;
		}
		if (rows.length != ROWS || bad > 0) {
			Sys.println('FAILED: $bad of $ROWS rows are wrong $when');
			Sys.exit(1);
		}
	}

	static function read(cnx:sys.db.Connection):Array<Dynamic> {
		return [for (r in cnx.request("SELECT")) r];
	}

	static function same(v:Dynamic, expected:Bytes):Bool {
		return Std.isOfType(v, Bytes) && (v : Bytes).compare(expected) == 0;
	}

	static function value(i:Int):Bytes
		return Bytes.ofString("value " + i);

	/** Has zero bytes in it, and is long enough to be a block of its own. **/
	static function blob(i:Int):Bytes {
		var b = Bytes.alloc(3000);
		for (k in 0...b.length) b.set(k, (k * 7 + i) & 0xFF);
		b.set(5, 0);
		return b;
	}

	// ---- the stand-in, protocol 4.1

	static function serve(server:sys.net.Socket) {
		var s = server.accept();
		var hello = new BytesBuffer();
		hello.addByte(10);
		hello.addString("5.0.0");
		hello.addByte(0);
		hello.addInt32(1);
		zeros(hello, 9);
		short(hello, 0x8200); // protocol 4.1, secure connection
		hello.addByte(33);
		short(hello, 2);
		short(hello, 0);
		zeros(hello, 1 + 10 + 13);
		send(s, 0, hello);
		receive(s);
		send(s, 2, ok());
		try {
			while (true) {
				receive(s); // any query has the same answer
				var id = 1;
				var columns = [
					{name: "bin", type: VAR_STRING, flags: BINARY},
					{name: "blob", type: BLOB, flags: BINARY},
					{name: "none", type: BLOB, flags: BINARY},
					{name: "nil", type: BLOB, flags: BINARY},
					{name: "text", type: VAR_STRING, flags: 0}
				];
				var count = new BytesBuffer();
				count.addByte(columns.length);
				send(s, id++, count);
				for (c in columns) {
					var b = new BytesBuffer();
					for (t in ["def", "", "t", "t", c.name, c.name]) put(b, Bytes.ofString(t));
					b.addByte(12);
					short(b, 33);
					b.addInt32(3000);
					b.addByte(c.type);
					short(b, c.flags);
					zeros(b, 3);
					send(s, id++, b);
				}
				send(s, id++, eof());
				for (i in 0...ROWS) {
					var b = new BytesBuffer();
					put(b, value(i));
					put(b, blob(i));
					put(b, Bytes.alloc(0));
					b.addByte(251); // NULL
					put(b, Bytes.ofString("text " + i));
					send(s, id++, b);
				}
				send(s, id++, eof());
			}
		} catch (_:haxe.io.Eof) {}
		s.close();
	}

	static function ok() {
		var b = new BytesBuffer();
		zeros(b, 7);
		return b;
	}

	static function eof() {
		var b = new BytesBuffer();
		b.addByte(0xFE);
		zeros(b, 4);
		return b;
	}

	static function zeros(b:BytesBuffer, n:Int)
		for (_ in 0...n) b.addByte(0);

	static function short(b:BytesBuffer, v:Int) {
		b.addByte(v & 0xFF);
		b.addByte(v >> 8);
	}

	static function put(b:BytesBuffer, v:Bytes) {
		if (v.length < 251)
			b.addByte(v.length);
		else {
			b.addByte(252);
			short(b, v.length);
		}
		b.add(v);
	}

	static function send(s:sys.net.Socket, id:Int, b:BytesBuffer) {
		var body = b.getBytes();
		s.output.writeUInt24(body.length);
		s.output.writeByte(id & 0xFF);
		s.output.write(body);
	}

	static function receive(s:sys.net.Socket) {
		var n = s.input.readUInt24();
		s.input.readByte();
		s.input.read(n);
	}
}
