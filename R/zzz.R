.onUnload <- function(libpath) {
  # Be defensive: never error during unload.
  try(stop_server(), silent = TRUE)
}