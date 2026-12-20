#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace awl {

using FileId = uint32_t;
using SymbolId = uint32_t;

constexpr FileId kInvalidFileId = 0xFFFFFFFFu;
constexpr SymbolId kInvalidSymbolId = 0xFFFFFFFFu;
constexpr uint64_t kMaxSourceFileBytes = 64ull * 1024ull * 1024ull;

struct SourceSpan {
  FileId file_id = kInvalidFileId;
  uint32_t begin = 0;
  uint32_t end = 0;

  bool is_valid() const { return file_id != kInvalidFileId && begin <= end; }
  uint32_t length() const { return end >= begin ? (end - begin) : 0; }
};

struct LineColumn {
  uint32_t line = 1;
  uint32_t column = 1;
};

struct SourceFile {
  FileId id = kInvalidFileId;
  std::string path;
  std::string content;
  std::vector<uint32_t> line_starts;
};

struct LoadError {
  std::string message;
};

class SourceManager {
 public:
  // Validates UTF-8, strips optional leading UTF-8 BOM, rejects NUL bytes and
  // oversized buffers, and indexes line start offsets for O(log L) lookup.
  std::optional<FileId> add_buffer(std::string path, std::string content,
                                   LoadError *err = nullptr);
  std::optional<FileId> load_file(const std::string &path,
                                  LoadError *err = nullptr);

  const SourceFile *get_file(FileId id) const;
  LineColumn line_column(FileId id, uint32_t byte_offset) const;
  std::string_view line_text(FileId id, uint32_t line_1based) const;
  std::string_view slice(SourceSpan span) const;
  size_t file_count() const { return files_.size(); }

 private:
  static bool validate_utf8_and_no_nul(std::string_view bytes,
                                       std::string *reason);
  static std::vector<uint32_t> compute_line_starts(std::string_view bytes);

  std::vector<SourceFile> files_;
};

// Flat interner assigning compact 32-bit SymbolIds for O(1) identifier checks.
class StringInterner {
 public:
  SymbolId intern(std::string_view text);
  std::string_view str(SymbolId id) const;
  size_t size() const { return strings_.size(); }

 private:
  struct ViewHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept {
      return std::hash<std::string_view>{}(sv);
    }
  };
  struct ViewEq {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept {
      return a == b;
    }
  };

  // Strings live in stable heap-owned std::string entries inside chunks so
  // string_view keys never dangle on resize.
  std::vector<std::string> strings_;
  std::unordered_map<std::string, SymbolId, ViewHash, ViewEq> table_;
};

}  // namespace awl
