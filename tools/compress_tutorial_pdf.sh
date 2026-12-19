#!/bin/sh
# Compress docs/tutorial.pdf in place with Ghostscript.
#
# The Chromium print-to-PDF export keeps every font subset and every page
# stream separate, which makes the tutorial about twice as large as it needs
# to be. Ghostscript rewrites the file, subsets the fonts again and reflates
# the streams. Text, links and page count survive; the tagged-PDF structure
# does not, so use qpdf if accessibility tagging matters more than size.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
pdf=${1:-"$root/docs/tutorial.pdf"}

if ! command -v gs >/dev/null 2>&1; then
  echo "compress_tutorial_pdf: ghostscript (gs) is required" >&2
  exit 1
fi
if [ ! -f "$pdf" ]; then
  echo "compress_tutorial_pdf: no such file: $pdf" >&2
  exit 1
fi

tmp=$(mktemp "${pdf}.tmp.XXXXXX")
trap 'rm -f "$tmp"' EXIT HUP INT TERM

gs -q -dNOPAUSE -dBATCH -dSAFER -sDEVICE=pdfwrite \
  -dPDFSETTINGS=/ebook \
  -dCompatibilityLevel=1.5 \
  -dEmbedAllFonts=true \
  -dSubsetFonts=true \
  -dCompressFonts=true \
  -dDetectDuplicateImages=true \
  -sOutputFile="$tmp" "$pdf"

mv "$tmp" "$pdf"
chmod 644 "$pdf"
trap - EXIT
ls -lh "$pdf"
