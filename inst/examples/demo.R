## inst/examples/demo.R
##
## Minimal local demo for bittyhttpR.
##
## Run:
##   source(system.file("examples", "demo.R", package = "bittyhttpR"))
##
## Then open:
##   http://127.0.0.1:3000/
##   http://127.0.0.1:3000/hello
##   http://127.0.0.1:3000/json

library(bittyhttpR)

# Choose a port for local testing
port <- 3000L

# Register handlers before or after start_server() (either is fine for this MVP).
register_handler(
  path = "/",
  fun = function(req) {
    paste0(
      "<!doctype html><html><head><meta charset='utf-8'><title>bittyhttpR</title></head>",
      "<body>",
      "<h1>bittyhttpR is running</h1>",
      "<p>Try <a href='/hello'>/hello</a> or <a href='/json'>/json</a></p>",
      "<p>Method: ",
      req$method,
      "</p>",
      "<p>Path: ",
      req$path,
      "</p>",
      "<p>Query: ",
      req$query_string,
      "</p>",
      "</body></html>"
    )
  },
  content_type = "text/html; charset=utf-8"
)

register_handler(
  path = "/hello",
  fun = function(req) {
    paste0(
      "Hello from R! You requested ",
      req$path,
      if (nzchar(req$query_string)) paste0("?", req$query_string) else ""
    )
  },
  content_type = "text/plain; charset=utf-8"
)

register_handler(
  path = "/json",
  fun = function(req) {
    # Keep JSON manual to avoid dependencies for MVP
    paste0(
      "{",
      "\"ok\":true,",
      "\"method\":\"",
      req$method,
      "\",",
      "\"path\":\"",
      req$path,
      "\",",
      "\"query\":\"",
      req$query_string,
      "\"",
      "}"
    )
  },
  content_type = "application/json"
)

run_server(port)
