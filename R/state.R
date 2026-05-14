# Package-private state -----------------------------------------------

if (!exists(".state", inherits = FALSE)) {
  .state <- new.env(parent = emptyenv())
}


.state$running <- FALSE
.state$server_xptr <- NULL
.state$prefix_stack <- character()

# The handler registry (path -> list(fun, content_type))
if (is.null(.state$handlers_env)) {
  .state$handlers_env <- new.env(parent = emptyenv())
}


.get_handlers_env <- function() {
  .state$handlers_env
}

.assert_running <- function() {
  if (!isTRUE(.state$running) || is.null(.state$server_xptr)) {
    stop("Server is not running", call. = FALSE)
  }
}

.assert_not_running <- function() {
  if (isTRUE(.state$running)) {
    stop("Server is already running", call. = FALSE)
  }
}

.normalize_path <- function(path) {
  if (!is.character(path) || length(path) != 1) {
    stop("path must be a scalar character", call. = FALSE)
  }

  if (!startsWith(path, "/")) {
    stop("path must start with '/'", call. = FALSE)
  }

  path
}

.current_prefix <- function() {
  ps <- .state$prefix_stack
  if (length(ps) == 0) {
    return("")
  }
  paste0(ps, collapse = "")
}

.normalize_prefix <- function(p) {
  if (!is.character(p) || length(p) != 1 || is.na(p)) {
    stop("prefix must be character(1)", call. = FALSE)
  }
  if (!startsWith(p, "/")) {
    p <- paste0("/", p)
  }
  sub("/+$", "", p) # drop trailing slashes, keep root-ish clean
}
