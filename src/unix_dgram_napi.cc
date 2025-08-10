#include <napi.h>
#include <uv.h>

#include <errno.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <map>

#define offset_of(type, member) ((intptr_t)((char *)&(((type *)8)->member) - 8))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offset_of(type, member)))

using namespace Napi;

struct SocketContext
{
  Napi::ThreadSafeFunction recvCb;
  Napi::ThreadSafeFunction writableCb;
  uv_poll_t handle;
  int fd;
};

static std::map<int, SocketContext *> watchers;

inline void SetNonBlock(int fd)
{
  int flags = fcntl(fd, F_GETFL);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

inline void SetCloExec(int fd)
{
  int flags = fcntl(fd, F_GETFD);
  fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

void OnRecv(SocketContext *sc)
{
  char scratch[65536];
  struct msghdr msg = {};
  struct iovec iov;

  union
  {
    struct sockaddr_un s;
    struct sockaddr_storage ss;
  } u_addr;

  iov.iov_base = scratch;
  iov.iov_len = sizeof(scratch);

  u_addr.s.sun_path[0] = '\0';

  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_name = &u_addr.ss;
  msg.msg_namelen = sizeof(u_addr.ss);

  ssize_t err;
  do
  {
    err = recvmsg(sc->fd, &msg, 0);
  } while (err == -1 && errno == EINTR);

  int status = err < 0 ? -errno : static_cast<int>(err);
  std::string data = err > 0 ? std::string(scratch, err) : "";
  std::string path = (u_addr.s.sun_path[0] != '\0') ? std::string(u_addr.s.sun_path) : "";

  sc->recvCb.BlockingCall([status, data, path](Napi::Env env, Function cb)
                          { cb.Call({Number::New(env, status),
                                     data.empty() ? env.Null() : Buffer<char>::Copy(env, data.data(), data.size()),
                                     path.empty() ? env.Null() : String::New(env, path)}); });
}

void OnWritable(SocketContext *sc)
{
  uv_poll_start(&sc->handle, UV_READABLE, [](uv_poll_t *handle, int status, int events)
                {
    SocketContext* sc = container_of(handle, SocketContext, handle);
    if (events & UV_READABLE) OnRecv(sc);
    if (events & UV_WRITABLE) OnWritable(sc); });
  sc->writableCb.BlockingCall([](Napi::Env env, Function cb)
                              { cb.Call({}); });
}

void StartWatcher(Napi::Env env, int fd, Function recv_cb, Function writable_cb)
{
  SocketContext *sc = new SocketContext;
  sc->fd = fd;
  sc->recvCb = ThreadSafeFunction::New(env, recv_cb, "recvCb", 0, 1);
  sc->writableCb = ThreadSafeFunction::New(env, writable_cb, "writableCb", 0, 1);

  uv_poll_init(uv_default_loop(), &sc->handle, fd);
  uv_poll_start(&sc->handle, UV_READABLE, [](uv_poll_t *handle, int status, int events)
                {
    SocketContext* sc = container_of(handle, SocketContext, handle);
    if (events & UV_READABLE) OnRecv(sc);
    if (events & UV_WRITABLE) OnWritable(sc); });

  watchers.insert({fd, sc});
}

void FreeSocketContext(uv_handle_t *handle)
{
  SocketContext *sc = container_of(handle, SocketContext, handle);
  delete sc;
}

void StopWatcher(int fd)
{
  auto iter = watchers.find(fd);
  if (iter != watchers.end())
  {
    SocketContext *sc = iter->second;
    sc->recvCb.Release();
    sc->writableCb.Release();
    uv_poll_stop(&sc->handle);
    uv_close(reinterpret_cast<uv_handle_t *>(&sc->handle), FreeSocketContext);
    watchers.erase(iter);
  }
}

Value Socket(const CallbackInfo &info)
{
  Env env = info.Env();
  int domain = info[0].As<Number>().Int32Value();
  int type = info[1].As<Number>().Int32Value();
  int protocol = info[2].As<Number>().Int32Value();
  Function recv_cb = info[3].As<Function>();
  Function writable_cb = info[4].As<Function>();

#if defined(SOCK_NONBLOCK)
  type |= SOCK_NONBLOCK;
#endif
#if defined(SOCK_CLOEXEC)
  type |= SOCK_CLOEXEC;
#endif

  int fd = socket(domain, type, protocol);
  if (fd == -1)
    return Number::New(env, -errno);

#if !defined(SOCK_NONBLOCK)
  SetNonBlock(fd);
#endif
#if !defined(SOCK_CLOEXEC)
  SetCloExec(fd);
#endif

  StartWatcher(env, fd, recv_cb, writable_cb);
  return Number::New(env, fd);
}

Value Close(const CallbackInfo &info)
{
  int fd = info[0].As<Number>().Int32Value();
  int err = 0;
  if (close(fd))
  {
    if (errno != EINTR && errno != EINPROGRESS)
      err = -errno;
  }
  StopWatcher(fd);
  return Number::New(info.Env(), err);
}

Value Bind(const CallbackInfo &info)
{
  Env env = info.Env();
  int fd = info[0].As<Number>().Int32Value();
  std::string path = info[1].As<String>().Utf8Value();

  sockaddr_un s = {};
  s.sun_family = AF_UNIX;
  strncpy(s.sun_path, path.c_str(), sizeof(s.sun_path) - 1);

  int err = 0;
  if (bind(fd, reinterpret_cast<sockaddr *>(&s), sizeof(s)) != 0)
  {
    err = -errno;
  }

  return Number::New(env, err);
}

Value SendTo(const CallbackInfo &info)
{
  Env env = info.Env();
  int fd = info[0].As<Number>().Int32Value();
  Buffer<char> buf = info[1].As<Buffer<char>>();
  size_t offset = info[2].As<Number>().Uint32Value();
  size_t length = info[3].As<Number>().Uint32Value();
  std::string path = info[4].As<String>().Utf8Value();

  sockaddr_un s = {};
  s.sun_family = AF_UNIX;
  strncpy(s.sun_path, path.c_str(), sizeof(s.sun_path) - 1);

  struct iovec iov;
  iov.iov_base = buf.Data() + offset;
  iov.iov_len = length;

  struct msghdr msg = {};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_name = reinterpret_cast<void *>(&s);
  msg.msg_namelen = sizeof(s);

  int r;
  do
  {
    r = sendmsg(fd, &msg, 0);
  } while (r == -1 && errno == EINTR);

  int err = (r == -1) ? -errno : 0;
  return Number::New(env, err);
}

Value Send(const CallbackInfo &info)
{
  Env env = info.Env();
  int fd = info[0].As<Number>().Int32Value();
  Buffer<char> buf = info[1].As<Buffer<char>>();

  struct iovec iov;
  iov.iov_base = buf.Data();
  iov.iov_len = buf.Length();

  struct msghdr msg = {};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;

  int r;
  do
  {
    r = sendmsg(fd, &msg, 0);
  } while (r == -1 && errno == EINTR);

  int err = 0;
  if (r == -1)
  {
    err = -errno;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS)
    {
      auto iter = watchers.find(fd);
      if (iter != watchers.end())
      {
        SocketContext *sc = iter->second;
        uv_poll_start(&sc->handle, UV_READABLE | UV_WRITABLE, [](uv_poll_t *handle, int status, int events)
                      {
          SocketContext* sc = container_of(handle, SocketContext, handle);
          if (events & UV_READABLE) OnRecv(sc);
          if (events & UV_WRITABLE) OnWritable(sc); });
        err = 1;
      }
    }
  }

  return Number::New(env, err);
}

Value Connect(const CallbackInfo &info)
{
  Env env = info.Env();
  int fd = info[0].As<Number>().Int32Value();
  std::string path = info[1].As<String>().Utf8Value();

  sockaddr_un s = {};
  s.sun_family = AF_UNIX;
  strncpy(s.sun_path, path.c_str(), sizeof(s.sun_path) - 1);

  int err = 0;
  if (connect(fd, reinterpret_cast<sockaddr *>(&s), sizeof(s)) != 0)
  {
    err = -errno;
  }

  return Number::New(env, err);
}

Object Init(Env env, Object exports)
{
  exports.Set("AF_UNIX", Number::New(env, AF_UNIX));
  exports.Set("SOCK_DGRAM", Number::New(env, SOCK_DGRAM));
  exports.Set("socket", Function::New(env, Socket));
  exports.Set("close", Function::New(env, Close));

  exports.Set("bind", Function::New(env, Bind));
  exports.Set("sendto", Function::New(env, SendTo));
  exports.Set("send", Function::New(env, Send));
  exports.Set("connect", Function::New(env, Connect));
  return exports;
}

NODE_API_MODULE(unix_dgram, Init)
