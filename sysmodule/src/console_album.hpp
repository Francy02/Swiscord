#pragma once

#include <switch.h>

#include <common/logger.hpp>
#include <swiscord/album.hpp>

// The two albums of the console, as the system keeps them. The connection to
// the system lasts as long as somebody is reading.
class ConsoleAlbum : public AlbumPlace {
 public:
  static std::shared_ptr<AlbumPlace> find(int place) {
    FsFileSystem system;
    // Without a microSD the second one is not there.
    if (R_FAILED(fsOpenImageDirectoryFileSystem(
            &system, place ? FsImageDirectoryId_Sd : FsImageDirectoryId_Nand)))
      return nullptr;
    return std::make_shared<ConsoleAlbum>(system);
  }
  explicit ConsoleAlbum(const FsFileSystem &system)
      : _system(std::make_shared<System>(system)) {}

  bool list(const std::string &folder, const Each &each) override {
    FsDir directory;
    if (R_FAILED(fsFsOpenDirectory(
            &_system->it, folder.c_str(),
            FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &directory)))
      return false;
    std::vector<FsDirectoryEntry> entries(16);  // 12 KB
    s64 count = 0;
    Result rc;
    while (R_SUCCEEDED(rc = fsDirRead(&directory, &count, entries.size(),
                                      entries.data())) &&
           count > 0)
      for (s64 i = 0; i < count; ++i)
        each(entries[i].name, entries[i].type == FsDirEntryType_Dir,
             static_cast<uint64_t>(entries[i].file_size));
    fsDirClose(&directory);
    return R_SUCCEEDED(rc);
  }

  std::unique_ptr<AlbumFile> open(const std::string &path) override {
    FsFile file;
    if (R_FAILED(fsFsOpenFile(&_system->it, path.c_str(), FsOpenMode_Read,
                              &file)))
      return nullptr;
    auto result = std::make_unique<File>(_system, file);
    return result->usable() ? std::move(result) : nullptr;
  }

 private:
  struct System {
    FsFileSystem it;
    explicit System(const FsFileSystem &system) : it(system) {}
    System(const System &) = delete;
    System &operator=(const System &) = delete;
    ~System() { fsFsClose(&it); }
  };

  class File : public AlbumFile {
   public:
    File(std::shared_ptr<System> system, const FsFile &file)
        : _system(std::move(system)), _file(file) {
      if (R_FAILED(fsFileGetSize(&_file, &_size))) _size = 0;
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() override { fsFileClose(&_file); }
    bool usable() const { return _size > 0; }
    uint64_t size() const override { return static_cast<uint64_t>(_size); }
    size_t read(uint64_t from, void *out, size_t size) override {
      u64 got = 0;
      return R_SUCCEEDED(fsFileRead(&_file, static_cast<s64>(from), out, size,
                                    FsReadOption_None, &got))
                 ? static_cast<size_t>(got)
                 : 0;
    }

   private:
    std::shared_ptr<System> _system;  // open until the file is closed
    FsFile _file;
    s64 _size = 0;
  };

  std::shared_ptr<System> _system;
};
