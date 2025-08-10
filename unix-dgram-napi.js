const events = require("node:events");
const dgram = require("node:dgram");
const { resolve } = require("node:path");
const {
  socket,
  bind,
  connect,
  sendto,
  send,
  close,
  AF_UNIX,
  SOCK_DGRAM,
} = require(resolve(__dirname, "./build/Release/unix_dgram_napi.node"));

function errnoException(errorno, syscall) {
  var e = new Error(syscall + " " + errorno);
  e.errno = e.code = errorno;
  e.syscall = syscall;
  return e;
}

function internalError(code, msg) {
  var e = new Error(msg);
  e.code = code;
  return e;
}

function recv(status, buf, path) {
  var rinfo = {
    size: buf.length,
    address: {},
    path: path,
  };
  this.emit("message", buf, rinfo);
}

function writable() {
  this.emit("writable");
}

function createSocket(type, listener) {
  if (type == "udp4" || type == "udp6")
    return dgram.createSocket(type, listener);

  return new Socket(type, listener);
}

class Socket extends events.EventEmitter {
  constructor(type, listener) {
    super();
    if (type != "unix_dgram")
      throw new Error("Unsupported socket type: " + type);

    var err = socket(
      AF_UNIX,
      SOCK_DGRAM,
      0,
      recv.bind(this),
      writable.bind(this)
    );
    if (err < 0) throw errnoException(err, "socket");

    this.fd = err;
    this.type = type;

    if (typeof listener === "function") this.on("message", listener);
  }

  bind(path) {
    var err = bind(this.fd, path);
    if (err < 0) this.emit("error", errnoException(err, "bind"));
    else this.emit("listening");
  }

  connect(path) {
    var err = connect(this.fd, path);
    if (err < 0) {
      this.emit("error", errnoException(err, "connect"));
    } else {
      this.connected = true;
      this.emit("connect");
    }
  }

  send(buf, offset, length, path, callback) {
    var err;
    if (this.connected) {
      err = send(this.fd, buf);
      callback = offset;
    } else {
      err = sendto(this.fd, buf, offset, length, path);
    }

    // FIXME defer error and callback to next tick?
    if (typeof callback === "function") {
      if (err < 0) {
        callback(errnoException(err, "send"));
      } else if (err === 1) {
        callback(internalError(err, "congestion"));
      } else {
        callback();
      }
    } else {
      if (err < 0) {
        this.emit("error", errnoException(err, "send"));
      } else if (err === 1) {
        this.emit("congestion", buf);
      }
    }
  }

  // compatibility
  sendto(buf, offset, length, path, callback) {
    return this.send(buf, offset, length, path, callback);
  }

  close() {
    var err = close(this.fd);
    if (err < 0) throw new errnoException(err, "close");
    this.fd = -1;
  }

  address() {
    throw new Error("not implemented");
  }

  setTTL(ttl) {
    throw new Error("not implemented");
  }

  setBroadcast(flag) {
    throw new Error("not implemented");
  }

  setMulticastTTL(ttl) {
    throw new Error("not implemented");
  }

  setMulticastLoopback(flag) {
    throw new Error("not implemented");
  }

  addMembership(multicastAddress, multicastInterface) {
    throw new Error("not implemented");
  }

  dropMembership(multicastAddress, multicastInterface) {
    throw new Error("not implemented");
  }
}

module.exports = {
  createSocket,
};
