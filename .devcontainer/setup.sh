#!/usr/bin/env bash
set -e  # Exit on error

# add necessary apt packages if missing
apt-get update && rm -rf /var/lib/apt/lists/*
# install LSP for R 
R --no-init-file -e 'install.packages("languageserver")'
# install formatter for R
curl -LsSf https://github.com/posit-dev/air/releases/download/0.9.0/air-installer.sh | sh	