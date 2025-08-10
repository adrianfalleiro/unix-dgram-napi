{
  "targets": [
    {
      "target_name": "unix_dgram_napi",
      "cflags!": [ "-fno-exceptions", ],
      "cflags_cc!": [ "-std=gnu++20" ],
      "cflags_cc": [ "-std=gnu++17" ],
      "sources": [ "src/unix_dgram_napi.cc" ],
      "include_dirs": [
        "<!@(node -p \"require('node-addon-api').include\")"
      ],
      "defines": [ "NAPI_DISABLE_CPP_EXCEPTIONS" ],
    }
  ]
}