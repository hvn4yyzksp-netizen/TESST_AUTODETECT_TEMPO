#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"

if [ -z "$IDF_PATH" ]; then
  echo "Error: IDF_PATH is not set. Run the ESP-IDF environment setup first."
  exit 1
fi

if [ -z "$1" ]; then
  echo "Usage: $0 <serial-port>"
  exit 1
fi

idf.py -p "$1" flash monitor
