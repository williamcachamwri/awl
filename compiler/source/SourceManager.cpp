#include "SourceManager.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace awl {

bool SourceManager::validate_utf8_and_no_nul(std::string_view bytes,
                                             std::string *reason) {
  const size_t n = bytes.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(bytes[i]);
    if (c == 0) {
      if (reason) *reason = "embedded NUL byte at offset " + std::to_string(i);
      return false;
    }
    if (c < 0x80) {
      ++i;
      continue;
    }

    size_t len = 0;
    uint32_t cp = 0;
    uint32_t min_cp = 0;
    if ((c & 0xE0) == 0xC0) {
      len = 2;
      cp = c & 0x1Fu;
      min_cp = 0x80u;
    } else if ((c & 0xF0) == 0xE0) {
      len = 3;
      cp = c & 0x0Fu;
      min_cp = 0x800u;
    } else if ((c & 0xF8) == 0xF0) {
      len = 4;
      cp = c & 0x07u;
      min_cp = 0x10000u;
    } else {
      if (reason) *reason = "invalid UTF-8 lead byte at offset " + std::to_string(i);
      return false;
    }

    if (i + len > n) {
      if (reason) *reason = "truncated UTF-8 sequence at offset " + std::to_string(i);
      return false;
    }
    for (size_t k = 1; k < len; ++k) {
      const unsigned char cont = static_cast<unsigned char>(bytes[i + k]);
      if ((cont & 0xC0) != 0x80) {
        if (reason) *reason = "invalid UTF-8 continuation byte at offset " + std::to_string(i + k);
        return false;
      }
      cp = (cp << 6) | (cont & 0x3Fu);
    }
    if (cp < min_cp || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
      if (reason) *reason = "invalid or overlong UTF-8 scalar at offset " + std::to_string(i);
      return false;
    }
    i += len;
  }
  return true;
}

std::vector<uint32_t> SourceManager::compute_line_starts(std::string_view bytes) {
  std::vector<uint32_t> starts;
  starts.push_back(0);
  const size_t n = bytes.size();
  for (size_t i = 0; i < n; ++i) {
    if (bytes[i] == '\n') {
      starts.push_back(static_cast<uint32_t>(i + 1));
    } else if (bytes[i] == '\r') {
      if (i + 1 < n && bytes[i + 1] == '\n') {
        ++i;
      }
      starts.push_back(static_cast<uint32_t>(i + 1));
    }
  }
  return starts;
}

std::optional<FileId> SourceManager::add_buffer(std::string path,
                                                std::string content,
                                                LoadError *err) {
  if (content.size() > kMaxSourceFileBytes) {
    if (err) {
      err->message = "source file '" + path + "' exceeds 64 MiB limit";
    }
    return std::nullopt;
  }
  // Strip optional UTF-8 BOM.
  if (content.size() >= 3 &&
      static_cast<unsigned char>(content[0]) == 0xEF &&
      static_cast<unsigned char>(content[1]) == 0xBB &&
      static_cast<unsigned char>(content[2]) == 0xBF) {
    content.erase(0, 3);
  }
  std::string reason;
  if (!validate_utf8_and_no_nul(content, &reason)) {
    if (err) {
      err->message = "source file '" + path + "': " + reason;
    }
    return std::nullopt;
  }
  FileId id = static_cast<FileId>(files_.size());
  SourceFile file;
  file.id = id;
  file.path = std::move(path);
  file.content = std::move(content);
  file.line_starts = compute_line_starts(file.content);
  files_.push_back(std::move(file));
  return id;
}

std::optional<FileId> SourceManager::load_file(const std::string &path,
                                               LoadError *err) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in.is_open()) {
    if (err) err->message = "cannot open source file '" + path + "'";
    return std::nullopt;
  }
  const auto end_pos = in.tellg();
  if (end_pos < 0) {
    if (err) err->message = "cannot determine size of '" + path + "'";
    return std::nullopt;
  }
  const uint64_t size = static_cast<uint64_t>(end_pos);
  if (size > kMaxSourceFileBytes) {
    if (err) err->message = "source file '" + path + "' exceeds 64 MiB limit";
    return std::nullopt;
  }
  in.seekg(0, std::ios::beg);
  std::string buf(static_cast<size_t>(size), '\0');
  if (size > 0 && !in.read(buf.data(), static_cast<std::streamsize>(size))) {
    if (err) err->message = "failed reading '" + path + "'";
    return std::nullopt;
  }
  return add_buffer(path, std::move(buf), err);
}

const SourceFile *SourceManager::get_file(FileId id) const {
  if (id >= files_.size()) return nullptr;
  return &files_[id];
}

LineColumn SourceManager::line_column(FileId id, uint32_t byte_offset) const {
  const SourceFile *f = get_file(id);
  if (!f || f->line_starts.empty()) return {};
  const uint32_t clamped =
      std::min<uint32_t>(byte_offset, static_cast<uint32_t>(f->content.size()));
  auto it = std::upper_bound(f->line_starts.begin(), f->line_starts.end(), clamped);
  size_t idx = (it == f->line_starts.begin())
                   ? 0
                   : static_cast<size_t>(std::distance(f->line_starts.begin(), it) - 1);
  return LineColumn{
      static_cast<uint32_t>(idx + 1),
      static_cast<uint32_t>(clamped - f->line_starts[idx] + 1),
  };
}

std::string_view SourceManager::line_text(FileId id, uint32_t line_1based) const {
  const SourceFile *f = get_file(id);
  if (!f || line_1based == 0 || line_1based > f->line_starts.size()) {
    return {};
  }
  const uint32_t start = f->line_starts[line_1based - 1];
  uint32_t end = (line_1based < f->line_starts.size())
                     ? f->line_starts[line_1based]
                     : static_cast<uint32_t>(f->content.size());
  while (end > start &&
         (f->content[end - 1] == '\n' || f->content[end - 1] == '\r')) {
    --end;
  }
  return std::string_view(f->content).substr(start, end - start);
}

std::string_view SourceManager::slice(SourceSpan span) const {
  const SourceFile *f = get_file(span.file_id);
  if (!f || span.begin > span.end || span.end > f->content.size()) {
    return {};
  }
  return std::string_view(f->content).substr(span.begin, span.end - span.begin);
}

SymbolId StringInterner::intern(std::string_view text) {
  auto it = table_.find(text);
  if (it != table_.end()) return it->second;
  const SymbolId id = static_cast<SymbolId>(strings_.size());
  strings_.emplace_back(text);
  table_.emplace(strings_.back(), id);
  return id;
}

std::string_view StringInterner::str(SymbolId id) const {
  if (id >= strings_.size()) return {};
  return strings_[id];
}

}  // namespace awl
