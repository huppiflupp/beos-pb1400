#!/bin/bash
# make-card.sh OUT BFS_IMAGE: CF card image: 28 MB HFS first (so that Mac OS does not offer to erase the card), BeOS (BFS, 256 MB) from sector 57344
# needs hformat (package hfsutils)
set -e; Z=${1:?}; Q=${2:?}; H=57344
rm -f "$Z"; truncate -s $((H*512)) "$Z"; hformat -l PB1400-BeOS "$Z" >/dev/null
cat "$Q" >> "$Z"; ls -l "$Z"
