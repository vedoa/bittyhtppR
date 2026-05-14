# get OS
if (!exists("sysName")) {
  sysName <- tolower(Sys.info()[["sysname"]])
} else {
  sysName <- tolower(sysName)
}

# set current path
packagePath <- file.path(getwd(), "env", sysName)

# check existence
if (!dir.exists(packagePath)) {
  # create if necessary
  dir.create(packagePath, recursive = TRUE)
  # inform user
  cat(paste0("Path ", packagePath, " created.\n"))
}

# add to libPaths
.libPaths(packagePath)

# delete from environment
rm(packagePath, sysName)

# inform user
cat(paste0("Environments loaded\n", paste0(.libPaths(), collapse = "\n")))
cat(paste0("\nCRAN set to:\n"), paste0(options()$repos, collapse = "\n"))
cat("\n")
