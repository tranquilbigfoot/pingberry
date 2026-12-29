#!/bin/bash
# Makes the pictures that the phone shows from the tap until the app is there, one for each
# screen and way of holding it. Needs ImageMagick with librsvg. Run it from the project folder:
#   bash branding/make-splash.sh
set -euo pipefail
mkdir -p branding/splash
# Q10 and Classic, Passport, Z30 (and others with 720p), Z10
for size in 720x720 1440x1440 720x1280 1280x720 768x1280 1280x768; do
    short=$(( ${size%x*} < ${size#*x} ? ${size%x*} : ${size#*x} )) logo=$(( short * 28 / 100 ))
    # The drawing is 114 units wide, at 72 dots per inch
    magick -size "$size" xc:'#3B1A4C' \
        \( -background none -density $(( logo * 72 / 114 + 1 )) branding/pingberry.svg -resize "${logo}x$logo" \) \
        -gravity center -composite -strip -depth 8 -define png:color-type=2 "branding/splash/splash-$size.png"
done
