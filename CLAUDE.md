# Transmission — working notes

Transmission BitTorrent client. C++ core in `libtransmission/`, web UI in `web/`, daemon in `daemon/`, GTK/Qt clients in their own dirs.

## Build & test

```bash
# First-time configure (already done; build/ exists)
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo

# Incremental build
cmake --build build -j$(nproc)

# Build a specific target
cmake --build build --target transmission-daemon -j$(nproc)
cmake --build build --target libtransmission-test -j$(nproc)

# Run tests
ctest --test-dir build --output-on-failure
```

Web UI sources live in `web/src/` (JS modules) and `web/assets/css/transmission-app.scss`. The daemon serves the bundled web client out of `web/public_html/` — see `handle_web_client` in `libtransmission/rpc-server.cc`.

## In progress: direct file download endpoint

Adding `GET /transmission/files/<torrent-id>/<file-index>[/<filename>]` so completed files can be downloaded straight from the daemon, plus a download icon in the web inspector's file list.

**Files touched:**
- `libtransmission/constants.h` — added `TrHttpServerFilesRelativePath = "files/"`.
- `libtransmission/rpc-server.cc` — new `handle_files()` + route dispatch in `handle_request()`. Uses libevent's `evbuffer_add_file()` (sendfile fast-path); helpers `parse_byte_range()` and `content_disposition_for()`.
- `web/src/file-row.js` — adds a download `<a>` element per file row; `refreshDownloadLinkHTML()` shows it only for single-file rows that are complete.
- `web/assets/css/transmission-app.scss` — extra grid column + SVG-mask download icon styling.

**Endpoint behavior:**
- `GET` / `HEAD` only. Returns 405 with `Allow: GET, HEAD` otherwise.
- 404 for unknown torrent id / out-of-range file index; 403 for incomplete files; 404 if the file isn't on disk.
- Rejects any path containing `..` (path-traversal guard) before touching the torrent lookup.
- Single-range `Range: bytes=…` supported (incl. suffix form `-N`); multi-range refused. 416 with `Content-Range: bytes */<size>` on bad range.
- `Content-Disposition: attachment` with RFC 5987 `filename*=UTF-8''…` plus an ASCII-fallback `filename=`.
- `Content-Type` from `mimetype_guess()` on the in-torrent subpath (not the on-disk filename).

**Inherits from `handle_request()`** (auth chain runs before the route dispatch): brute-force throttle, IP whitelist, CORS preflight, HTTP Basic auth, hostname whitelist. **Skips** the `X-Transmission-Session-Id` CSRF check — same as `web/` does — because GETs aren't state-changing.

**Web UI:** The download anchor is appended to each file row in `FileRow.createRow()`; visibility is recomputed in `refreshDownloadLinkHTML()`, called from both `refreshStateHTML()` and `refreshProgressHTML()`. Folder rows (multi-index) never show the icon. Click is `stopPropagation`'d so it doesn't trigger the row's rename menu.

**Still to do / verify:**
- Confirm the C++ side builds (check `build/` output) and that the existing rpc test suite still passes.
- No tests yet for `handle_files()` — `tests/libtransmission/rpc-test.cc` is the natural home; needs at least a happy-path GET, a Range request, a 403 for incomplete, and a `..` rejection.
- `docs/rpc-spec.md` doesn't yet document the new endpoint.
- No web-UI tests touched; manual verification in a browser is the gap.

## House style cues from recent commits

Recent commits favor short Conventional-Commits prefixes (`refactor:`, `perf:`, `docs(rpc):`). PRs are numbered (`(#8890)`). C++ uses `std::string_view`, `tr_` prefix for free functions, `[[nodiscard]]` on pure helpers — match that.
