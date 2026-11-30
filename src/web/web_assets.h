#pragma once

// Strony WWW wbudowane w firmware (scripts/build/embed_web.py, źródła w web/).
// Wszystkie zasoby są skompresowane gzipem.

#include <cstddef>
#include <cstdint>

namespace web
{

struct Asset
{
  const char *path; // np. "/app.js"
  const char *type; // Content-Type
  const uint8_t *data;
  size_t len;
};

// nullptr = brak zasobu. "/" oznacza "/index.html".
const Asset *find_asset(const char *path);
// Skrót wszystkich plików – ETag (cache przeglądarki do zmiany firmware WWW).
const char *assets_hash();

} // namespace web
