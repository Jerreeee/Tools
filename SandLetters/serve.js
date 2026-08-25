// Local viewer for SandLetters.html.
//
// SandLetters.html is the single source of truth and is stored WITHOUT a
// <!doctype>/<html>/<head>/<body> shell, because that is what the Claude
// Artifact publisher expects — it supplies the shell itself. A browser needs
// the shell to avoid quirks mode, so this server wraps the file on the way out
// rather than keeping a second, drift-prone copy on disk.
//
//   node serve.js            -> http://localhost:3010
//   node serve.js 4000       -> http://localhost:4000
//   node serve.js --build    -> writes SandLetters-standalone.html
//
// The file is re-read on every request, so editing SandLetters.html and hitting
// refresh is enough — no restart.
//
// --build emits a double-clickable copy for phones and tablets: same content,
// with the shell baked in. It is a generated file — never edit it, regenerate it.
// Offline it falls back to system fonts, since the only external reference in the
// page is the Google Fonts stylesheet. Everything else is self-contained.

const http = require('http');
const fs = require('fs');
const path = require('path');

const SOURCE = path.join(__dirname, 'SandLetters.html');
const STANDALONE = path.join(__dirname, 'SandLetters-standalone.html');
const PORT = Number(process.argv[2]) || 3010;

const HEAD =
  '<!doctype html>\n<html lang="en">\n<head>\n' +
  '<meta charset="utf-8">\n' +
  '<meta name="viewport" content="width=device-width,initial-scale=1">\n';
const TAIL = '\n</head>\n<body></body>\n</html>\n';

if (process.argv.includes('--build')) {
  const body = fs.readFileSync(SOURCE, 'utf8');
  fs.writeFileSync(STANDALONE, HEAD + body + TAIL, 'utf8');
  const kb = (fs.statSync(STANDALONE).size / 1024).toFixed(1);
  console.log('wrote ' + STANDALONE + ' (' + kb + ' KB)');
  console.log('Double-clickable, and works offline apart from webfonts.');
  process.exit(0);
}

http
  .createServer((req, res) => {
    const url = req.url.split('?')[0];
    if (url !== '/' && url !== '/index.html') {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Only / is served. The tool is a single self-contained file.');
      return;
    }
    fs.readFile(SOURCE, 'utf8', (err, body) => {
      if (err) {
        res.writeHead(500, { 'Content-Type': 'text/plain; charset=utf-8' });
        res.end('Could not read ' + SOURCE + '\n' + err.message);
        return;
      }
      res.writeHead(200, {
        'Content-Type': 'text/html; charset=utf-8',
        'Cache-Control': 'no-store',
      });
      res.end(HEAD + body + TAIL);
    });
  })
  .listen(PORT, '127.0.0.1', () => {
    console.log('Sand letters on http://localhost:' + PORT);
    console.log('serving ' + SOURCE + ' (re-read on every request)');
  });
