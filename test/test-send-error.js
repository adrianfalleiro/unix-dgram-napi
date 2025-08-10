const assert = require("node:assert");
const fs = require("node:fs");

const unix = require("../lib/unix-dgram-napi");
const SOCKNAME = "/tmp/unix_dgram.sock";

try {
  fs.unlinkSync(SOCKNAME);
} catch (e) {
  /* swallow */
}

const client = unix.createSocket("unix_dgram", function (buf, rinfo) {
  console.error("client recv", arguments);
  assert(0);
});

client.once("error", function (err) {
  console.log("err", err);
  assert.ok(err);
  client.once("error", function (err) {
    console.log("err", err);
    assert.ifError(err);
  });

  client.send(Buffer.from("ERROR2"), 0, 6, SOCKNAME, function (err) {
    console.log("err", err);
    assert.ok(err);
    client.close();
  });
});

client.send(Buffer.from("ERROR1"), 0, 6, SOCKNAME);
