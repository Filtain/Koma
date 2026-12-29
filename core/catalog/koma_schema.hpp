#pragma once

namespace koma::catalog {
inline constexpr char schema[] = R"KOMA(
CREATE TABLE IF NOT EXISTS photos (
  id TEXT PRIMARY KEY,
  path TEXT UNIQUE NOT NULL,
  folder TEXT NOT NULL,
  filename TEXT NOT NULL,
  ext TEXT NOT NULL,
  is_raw INTEGER NOT NULL DEFAULT 0,
  width INTEGER NOT NULL DEFAULT 0,
  height INTEGER NOT NULL DEFAULT 0,
  captured_at TEXT NOT NULL DEFAULT '',
  camera TEXT NOT NULL DEFAULT '',
  imported_at INTEGER NOT NULL,
  import_batch TEXT NOT NULL DEFAULT '',
  rating INTEGER NOT NULL DEFAULT 0,
  color_tag INTEGER NOT NULL DEFAULT 0,
  favorite INTEGER NOT NULL DEFAULT 0,
  edited INTEGER NOT NULL DEFAULT 0,
  edit_json TEXT NOT NULL DEFAULT '');
CREATE INDEX IF NOT EXISTS idx_photos_folder ON photos(folder);
CREATE INDEX IF NOT EXISTS idx_photos_imported ON photos(imported_at DESC);
CREATE INDEX IF NOT EXISTS idx_photos_batch ON photos(import_batch);
CREATE TABLE IF NOT EXISTS albums (
  id TEXT PRIMARY KEY,
  name TEXT NOT NULL,
  created_at INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS album_photos (
  album_id TEXT NOT NULL,
  photo_id TEXT NOT NULL,
  added_at INTEGER NOT NULL,
  PRIMARY KEY (album_id, photo_id),
  FOREIGN KEY (album_id) REFERENCES albums(id) ON DELETE CASCADE,
  FOREIGN KEY (photo_id) REFERENCES photos(id) ON DELETE CASCADE);
CREATE TABLE IF NOT EXISTS variants (
  id TEXT PRIMARY KEY,
  photo_id TEXT NOT NULL,
  name TEXT NOT NULL,
  edit_json TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL,
  FOREIGN KEY (photo_id) REFERENCES photos(id) ON DELETE CASCADE);
CREATE INDEX IF NOT EXISTS idx_variants_photo ON variants(photo_id, created_at ASC);
CREATE TABLE IF NOT EXISTS koma_meta (
  key TEXT PRIMARY KEY, value TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS edit_history (
  photo_id TEXT NOT NULL REFERENCES photos(id) ON DELETE CASCADE,
  revision INTEGER NOT NULL,
  request TEXT NOT NULL UNIQUE,
  variant_id TEXT NOT NULL DEFAULT '',
  edit_json TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  PRIMARY KEY (photo_id, revision)
);
)KOMA";
}
