require('esbuild').buildSync({entryPoints:['web/install.js'],bundle:true,format:'esm',minify:true,outfile:'docs/install.js'});
