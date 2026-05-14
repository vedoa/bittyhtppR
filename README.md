# bittyhttpR

A minimal, **single-threaded** HTTP server for R that embeds **BittyHTTP** and is driven by **explicit polling** from R.

This package is intentionally small and debuggable: handlers are plain R functions called synchronously during `poll_server()`, and responses are **single strings** with a **per-handler `Content-Type`**.

## Why BittyHTTP?

BittyHTTP is designed as a small, embeddable web server where you run the server by calling `WS_Tick()` regularly after starting it with `WS_Start()`. [1](http://www.bittyhttp.com/Doc/HelloWorld.html)[2](https://hackaday.io/project/176244-bittyhttp/details)[3](https://github.com/TheBeef/BittyHTTP)  
It expects you to provide a small set of integration hooks (`ReadElapsedClock()`, `FS_GetFileProperties()`, `FS_SendFile()`) and to drive its main loop using `WS_Tick()`. [2](https://hackaday.io/project/176244-bittyhttp/details)[1](http://www.bittyhttp.com/Doc/HelloWorld.html)

## Features (MVP)

- **No threads**: server runs in the same thread as R.
- **Polling-driven**: progress happens only when you call `poll_server(n)`.
- **Minimal handler model**:
  - `register_handler(path, fun, content_type=...)`
  - `fun(req)` returns a single `character(1)` response body
  - content-type is set per handler
- **Minimal request object** passed to handlers:
  - `req$method`, `req$path`, `req$query_string`, `req$body`

## Non-features (by design)

- No streaming responses
- No websockets
- No long-polling / async I/O
- No background threads

## Installation (from source)

TODO

## Quickstart

```R
library(bittyhttpR)

register_handler(
  "/hello",
  function(req) paste0("Hello! You requested ", req$path),
  content_type = "text/plain; charset=utf-8"
)

start_server(3000L)

# Drive the server manually
poll_server(100L)

stop_server()
```