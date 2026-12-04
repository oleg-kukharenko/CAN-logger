#!/bin/sh
# Exports one render material (or the cover) of the enclosure model as STL for cl_scene.py.
# usage: export_stl.sh <material|cover> <false|true>   (true = LTE option fitted)
set -eu
m=$1
lte=${2:-false}
cd "$(dirname "$0")/../.."
out="renders/src/stl_$lte"
mkdir -p "$out"
if [ "$m" = cover ]; then
    openscad -D 'part="cover"' -o "$out/X_cover.stl" cl_logger.scad
else
    openscad -D "mat=\"$m\"" -D 'show="open"' -D "lte=$lte" -o "$out/X_$m.stl" cl_logger.scad
fi
