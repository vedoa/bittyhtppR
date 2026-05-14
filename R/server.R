#' Start the embedded BittyHTTP server
#'
#' Starts a single-threaded HTTP server on the given port. The server makes
#' progress only when you call [poll_server()].
#'
#' @param port Integer TCP port (1-65535).
#' @return Invisibly TRUE on success.
#' @export
start_server <- function(port) {
  .assert_not_running()

  if (!is.numeric(port) || length(port) != 1 || is.na(port)) {
    stop("port must be a single, non-NA number", call. = FALSE)
  }
  port <- as.integer(port)
  if (port < 1L || port > 65535L) {
    stop("port must be between 1 and 65535", call. = FALSE)
  }

  handlers_env <- .get_handlers_env()

  xptr <- .Call("c_start_server", port, handlers_env, PACKAGE = "bittyhttpR")

  .state$server_xptr <- xptr
  .state$running <- TRUE

  invisible(TRUE)
}


#' Poll the server event loop
#'
#' Calls the native tick function `n` times. This is the only way the server
#' accepts connections and processes requests (no background threads).
#'
#' @param n Number of ticks to run (positive integer).
#' @return Invisibly TRUE.
#' @export
poll_server <- function(n = 1) {
  .assert_running()

  if (!is.numeric(n) || length(n) != 1 || is.na(n)) {
    stop("n must be a single, non-NA number", call. = FALSE)
  }
  n <- as.integer(n)
  if (n < 1L) {
    stop("n must be >= 1", call. = FALSE)
  }

  .Call("c_poll_server", n, PACKAGE = "bittyhttpR")
  invisible(TRUE)
}


#' Stop the server
#'
#' Shuts down the server and frees native resources. Safe to call multiple times.
#' Also clears all registered handlers.
#'
#' @return Invisibly TRUE.
#' @export
stop_server <- function() {
  if (!isTRUE(.state$running) || is.null(.state$server_xptr)) {
    # idempotent
    .state$server_xptr <- NULL
    .state$running <- FALSE
    return(invisible(TRUE))
  }

  .Call("c_stop_server", PACKAGE = "bittyhttpR")

  .state$server_xptr <- NULL
  .state$running <- FALSE

  invisible(TRUE)
}


#' Register a request handler
#'
#' Registers an R function for an exact path match. The function is called as
#' `fun(req)` and must return a single string (the response body).
#'
#' @param path Request path beginning with "/".
#' @param fun Function with signature `fun(req)`.
#' @param content_type Content-Type header for responses from this handler.
#' @return Invisibly TRUE.
#' @export
register_handler <- function(
  path,
  fun,
  content_type = "text/plain; charset=utf-8"
) {
  path <- .normalize_path(path)

  if (!is.function(fun)) {
    stop("fun must be a function", call. = FALSE)
  }

  if (
    !is.character(content_type) ||
      length(content_type) != 1 ||
      is.na(content_type) ||
      !nzchar(content_type)
  ) {
    stop("content_type must be a non-empty character scalar", call. = FALSE)
  }

  full_path <- paste0(.current_prefix(), path)
  handlers_env <- .get_handlers_env()
  handlers_env[[full_path]] <- list(
    fun = fun,
    content_type = content_type
  )

  invisible(TRUE)
}

#' Clear all registered handlers
#'
#' Removes every registered route/handler from the in-memory registry.
#' Use this only when you intentionally want a clean routing table
#' (e.g., during development or before registering a new set of routes).
#'
#' @return Invisibly TRUE.
#' @export
clear_handlers <- function() {
  env <- .get_handlers_env()
  nms <- ls(envir = env, all.names = TRUE)
  if (length(nms)) rm(list = nms, envir = env)
  invisible(TRUE)
}

#' Group route registrations under a common path prefix
#'
#' @param prefix Character(1). Prefix to apply (e.g. "/api/v1")
#' @param expr Code block that registers handlers.
#' @return Invisibly TRUE.
#' @export
group <- function(prefix, expr) {
  prefix <- .normalize_prefix(prefix)

  .state$prefix_stack <- c(.state$prefix_stack, prefix)
  on.exit(
    {
      .state$prefix_stack <- head(.state$prefix_stack, -1)
    },
    add = TRUE
  )

  force(expr)
  invisible(TRUE)
}

#' Run the HTTP server loop
#'
#' Convenience helper that starts the HTTP server and continuously polls it
#' in a loop. This function blocks the R session while running and is intended
#' for interactive use.
#'
#' @param port Integer. TCP port to listen on.
#' @param ticks_per_cycle Integer. Number of polling ticks per loop iteration.
#' @param sleep Numeric. Seconds to sleep between loop iterations.
#'
#' @details
#' This function calls \code{start_server()} and then repeatedly calls
#' \code{poll_server()} in a \code{repeat} loop. A short sleep is used
#' between iterations to avoid excessive CPU usage.
#'
#' The loop runs until it is manually interrupted (e.g. via Ctrl + C).
#' On exit, \code{stop_server()} is called automatically.
#'
#' @return Invisibly returns \code{TRUE}.
#'
#' @examples
#' \dontrun{
#' register_handler(
#'   "/hello",
#'   function(req) "Hello world",
#'   "text/plain"
#' )
#'
#' run_server(3000L)
#' # open http://127.0.0.1:3000/hello
#' }
#'
#' @export
run_server <- function(
  port = 3000L,
  ticks_per_cycle = 10L,
  sleep = 0.01
) {
  start_server(as.integer(port))
  on.exit(stop_server(), add = TRUE)

  repeat {
    poll_server(as.integer(ticks_per_cycle))
    if (!is.numeric(sleep) || sleep <= 0) {
      sleep <- 0.01
    }
    if (is.numeric(sleep) && sleep > 0) {
      Sys.sleep(sleep)
    }
  }

  invisible(TRUE)
}
