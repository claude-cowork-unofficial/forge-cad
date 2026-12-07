#!/bin/sh
set -e
cd "$(dirname "$0")"
npx esbuild src/main.js --bundle --format=iife --outfile=dist/app.js --minify --log-level=warning --legal-comments=none
npx esbuild src/kernel-worker.js --bundle --format=iife --outfile=dist/kernel.js --minify --external:node:* --log-level=error --legal-comments=none
npx esbuild src/fea-worker.js --bundle --format=iife --outfile=dist/fea.js --minify --log-level=warning --legal-comments=none
cp web/index.html dist/index.html
[ -f dist/occ.wasm.gz ] || gzip -9 -c node_modules/replicad-opencascadejs/dist/replicad_single.wasm > dist/occ.wasm.gz
ls -la dist
