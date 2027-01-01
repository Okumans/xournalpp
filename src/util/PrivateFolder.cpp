#include "util/PrivateFolder.h"

#include <algorithm>  // for sort, min, any_of
#include <chrono>     // for milliseconds
#include <set>        // for set
#include <thread>     // for sleep_for
#include <utility>    // for move, exchange

#include <glib.h>  // for g_uuid_string_random, g_warning

#include "util/StringUtils.h"          // for char_cast
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace xoj::util {

namespace {
constexpr const char* PREFIX = "job-";
constexpr const char* LOCK_EXTENSION = ".lock";
/// A program which was killed may need a moment to let go of its files
constexpr int REMOVE_TRIES = 3;
constexpr auto REMOVE_PAUSE = std::chrono::milliseconds(50);
/// Each takes one level of folders away. Somebody who goes on writing into the folder is not waited for
constexpr int MAX_ROUNDS = 10000;

fs::path toPath(std::string_view name) {
#ifdef _WIN32
    return fs::path(std::u8string(name.begin(), name.end())).make_preferred();
#else
    return fs::path(name);
#endif
}

/// Nothing if it cannot be a text, which Windows allows
std::optional<std::string> toName(const fs::path& path) {
#ifdef _WIN32
    try {
        const std::u8string text = path.generic_u8string();
        return std::string(text.begin(), text.end());
    } catch (const std::exception&) {
        return std::nullopt;
    }
#else
    return path.native();
#endif
}

/// The parts of a name, or nothing if it is none: ".." is no link, and the system would follow it
std::vector<fs::path> partsOf(std::string_view name) {
    std::vector<fs::path> parts;
    while (true) {
        const size_t end = std::min(name.find('/'), name.size());
        const std::string_view part = name.substr(0, end);
        bool usable = !part.empty() && part != "." && part != ".." && part.find('\0') == std::string_view::npos;
#ifdef _WIN32
        // They would be another folder, a stream of the file, any letter, or a printer
        usable = usable && isNameOnWindows(part);
#endif
        if (!usable) {
            return {};
        }
        parts.push_back(toPath(part));
        if (end == name.size()) {
            return parts;
        }
        name.remove_prefix(end + 1);
    }
}

std::string randomName() { return OwnedCString::assumeOwnership(g_uuid_string_random()).get(); }

std::error_code notThere() { return std::make_error_code(std::errc::no_such_file_or_directory); }
/// For writing: there is something which must not be written to
std::error_code refused() { return std::make_error_code(std::errc::permission_denied); }

#ifdef _WIN32

constexpr DWORD SHARE_ALL = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

std::error_code lastError() {
    switch (const DWORD code = GetLastError()) {
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
        case ERROR_DISK_QUOTA_EXCEEDED:
            return std::make_error_code(std::errc::no_space_on_device);
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
            return notThere();
        default:
            return {static_cast<int>(code), std::system_category()};
    }
}

/// With it a path may be long, and a name like "nul" is that of a file and not of a device
std::wstring longPath(const fs::path& path) {
    const std::wstring full = fs::absolute(path).make_preferred().wstring();
    if (full.starts_with(L"\\\\?\\")) {
        return full;
    }
    return full.starts_with(L"\\\\") ? L"\\\\?\\UNC" + full.substr(1) : L"\\\\?\\" + full;
}

/// Where the opened file really is, in the capitals which it has there. Empty if that cannot be told
std::wstring finalPath(HANDLE handle) {
    std::wstring result(512, L'\0');
    for (;;) {
        // Not with a letter for the drive: some have none
        const DWORD length = GetFinalPathNameByHandleW(handle, result.data(), static_cast<DWORD>(result.size()),
                                                       FILE_NAME_NORMALIZED | VOLUME_NAME_NT);
        if (length < result.size()) {
            result.resize(length);  // 0 after an error
            return result;
        }
        result.resize(length + 1);
    }
}

bool isLink(DWORD attributes) { return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }
bool isFolder(DWORD attributes) { return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }

#else

std::error_code lastError() {
    return std::make_error_code(errno == EDQUOT ? std::errc::no_space_on_device : static_cast<std::errc>(errno));
}

/// Calls it again if a signal came in between
template <class Fn>
auto untilDone(Fn call) {
    auto result = call();
    while (result == -1 && errno == EINTR) {
        result = call();
    }
    return result;
}

#endif
}  // namespace

bool isNameOnWindows(std::string_view part) {
    if (part.empty() || part.back() == '.' || part.back() == ' ' || std::any_of(part.begin(), part.end(), [](char c) {
            return static_cast<unsigned char>(c) < 0x20 ||
                   std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos;
        })) {
        return false;
    }
    // A device is meant whatever the ending is, and with spaces before it
    std::string stem(part.substr(0, part.find('.')));
    stem.erase(stem.find_last_not_of(' ') + 1);
    for (char& c: stem) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    for (const char* device: {"con", "prn", "aux", "nul", "conin$", "conout$"}) {
        if (stem == device) {
            return false;
        }
    }
    if (!stem.starts_with("com") && !stem.starts_with("lpt")) {
        return true;
    }
    // The small 1, 2 and 3 above the line count as well
    const std::string number = stem.substr(3);
    return !(number.size() == 1 && number[0] >= '0' && number[0] <= '9') && number != "\u00b9" && number != "\u00b2" &&
           number != "\u00b3";
}

/**
 * A folder which is open. What is done in it is done in this one, whatever its path leads to meanwhile. On Windows
 * that is so because nobody can rename or delete it as long as it is open.
 */
class PrivateFolder::Directory final {
public:
    enum class Kind { FILE, FOLDER, OTHER };  // OTHER: links, and what is no file
    struct Entry {
        fs::path name;
        Kind kind;
    };

    /// Nothing if there is none, or a link
    static std::unique_ptr<Directory> open(const fs::path& path);
    ~Directory();
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;

    std::unique_ptr<Directory> sub(const fs::path& name) const;
    bool makeSub(const fs::path& name) const;
    std::optional<OpenFile> file(const fs::path& name, bool write, std::error_code& error) const;
    std::vector<Entry> entries() const;
    /// A file, an empty folder, or a link and not what it leads to
    bool remove(const fs::path& name) const;
    /// Gives this user all rights to a folder in it: an archive may bring one without
    void unlockSub(const fs::path& name) const;
    bool moveTo(const fs::path& name, const Directory& other, const fs::path& newName) const;
    /// Deletes all that is in it
    void clear() const;

#ifdef _WIN32
    /// Whether the opened file is the one with these names below this folder, which is the first one
    bool isAt(HANDLE file, const std::vector<fs::path>& parts) const;
#endif

private:
#ifdef _WIN32
    Directory(HANDLE handle, std::wstring path): handle(handle), path(std::move(path)) {}
    static std::unique_ptr<Directory> openAt(std::wstring path);
    std::wstring at(const fs::path& name) const { return path + L'\\' + name.native(); }
    /// Whether what is there has exactly this name: Windows also finds it with other capitals, and by a short name
    bool isSpelledSo(const fs::path& name) const;

    HANDLE handle;
    std::wstring path;  ///< As longPath()
#else
    explicit Directory(int fd): fd(fd) {}
    static std::unique_ptr<Directory> openAt(int folder, const char* name);

    int fd;
#endif
};

#ifdef _WIN32

OpenFile::~OpenFile() {
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}
OpenFile::OpenFile(OpenFile&& other) noexcept: handle(std::exchange(other.handle, INVALID_HANDLE_VALUE)) {}

auto OpenFile::openChosen(const fs::path& path, std::error_code& error) -> std::optional<OpenFile> {
    OpenFile file(CreateFileW(longPath(path).c_str(), GENERIC_READ, SHARE_ALL, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.handle == INVALID_HANDLE_VALUE) {
        error = lastError();
        return std::nullopt;
    }
    if (GetFileType(file.handle) != FILE_TYPE_DISK) {
        error = refused();
        return std::nullopt;
    }
    return file;
}

auto OpenFile::stamp() const -> std::optional<Stamp> {
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(handle, &info)) {
        return std::nullopt;
    }
    const auto join = [](DWORD high, DWORD low) { return (std::uint64_t{high} << 32) | low; };
    return Stamp{
            info.dwVolumeSerialNumber, join(info.nFileIndexHigh, info.nFileIndexLow),
            join(info.nFileSizeHigh, info.nFileSizeLow),
            static_cast<std::int64_t>(join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime))};
}

size_t OpenFile::read(std::uint64_t offset, char* to, size_t size, std::error_code& error) const {
    OVERLAPPED place{};
    place.Offset = static_cast<DWORD>(offset);
    place.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD got = 0;
    if (!ReadFile(handle, to, static_cast<DWORD>(std::min<size_t>(size, 1U << 30)), &got, &place) &&
        GetLastError() != ERROR_HANDLE_EOF) {
        error = lastError();
        return 0;
    }
    return got;
}

std::error_code OpenFile::append(const char* data, size_t size) const {
    while (size > 0) {
        DWORD written = 0;
        if (!WriteFile(handle, data, static_cast<DWORD>(std::min<size_t>(size, 1U << 30)), &written, nullptr)) {
            return lastError();
        }
        data += written;
        size -= written;
    }
    return {};
}

auto PrivateFolder::Directory::openAt(std::wstring path) -> std::unique_ptr<Directory> {
    // Without FILE_SHARE_DELETE, see above
    const HANDLE handle =
            CreateFileW(path.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    std::unique_ptr<Directory> result(new Directory(handle, std::move(path)));
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(handle, &info) || isLink(info.dwFileAttributes) ||
        !isFolder(info.dwFileAttributes)) {
        return nullptr;
    }
    return result;
}

auto PrivateFolder::Directory::open(const fs::path& path) -> std::unique_ptr<Directory> {
    return openAt(longPath(path));
}
PrivateFolder::Directory::~Directory() { CloseHandle(handle); }

auto PrivateFolder::Directory::sub(const fs::path& name) const -> std::unique_ptr<Directory> {
    auto result = openAt(at(name));
    return result && isSpelledSo(name) ? std::move(result) : nullptr;
}

bool PrivateFolder::Directory::isSpelledSo(const fs::path& name) const {
    WIN32_FIND_DATAW data;
    const HANDLE search = FindFirstFileW(at(name).c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        return false;
    }
    FindClose(search);
    return name.native() == data.cFileName;
}

bool PrivateFolder::Directory::makeSub(const fs::path& name) const {
    return CreateDirectoryW(at(name).c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

auto PrivateFolder::Directory::file(const fs::path& name, bool write, std::error_code& error) const
        -> std::optional<OpenFile> {
    const HANDLE handle =
            CreateFileW(at(name).c_str(), write ? FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE : GENERIC_READ,
                        SHARE_ALL, nullptr, write ? OPEN_ALWAYS : OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = lastError();
        return std::nullopt;
    }
    OpenFile file(handle);
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(handle, &info) || isLink(info.dwFileAttributes) ||
        isFolder(info.dwFileAttributes) || info.nNumberOfLinks != 1 || !isSpelledSo(name)) {
        error = write ? refused() : notThere();
        return std::nullopt;
    }
    return file;
}

bool PrivateFolder::Directory::isAt(HANDLE file, const std::vector<fs::path>& parts) const {
    std::wstring wanted = finalPath(handle);
    if (wanted.empty()) {
        return false;
    }
    for (const fs::path& part: parts) {
        wanted += L'\\' + part.native();
    }
    return finalPath(file) == wanted;
}

auto PrivateFolder::Directory::entries() const -> std::vector<Entry> {
    std::vector<Entry> result;
    WIN32_FIND_DATAW data;
    const HANDLE search = FindFirstFileW((path + L"\\*").c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) {
        return result;
    }
    do {
        const std::wstring_view name = data.cFileName;
        if (name != L"." && name != L"..") {
            const DWORD attributes = data.dwFileAttributes;
            result.push_back({fs::path(name), isLink(attributes)   ? Kind::OTHER :
                                              isFolder(attributes) ? Kind::FOLDER :
                                                                     Kind::FILE});
        }
    } while (FindNextFileW(search, &data));
    FindClose(search);
    return result;
}

bool PrivateFolder::Directory::remove(const fs::path& name) const {
    const HANDLE file = CreateFileW(at(name).c_str(), DELETE, SHARE_ALL, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    // FileDispositionInfoEx, which not all headers have: the name is free at once, and a file which is read only is
    // deleted without changing its attributes, which would be those of all its names
    struct {
        DWORD flags;
    } how{0x1 /* delete */ | 0x2 /* as POSIX does */ | 0x10 /* also if read only */};
    bool done = SetFileInformationByHandle(file, static_cast<FILE_INFO_BY_HANDLE_CLASS>(21), &how, sizeof(how));
    if (!done) {
        FILE_DISPOSITION_INFO simple{};
        simple.DeleteFile = TRUE;
        done = SetFileInformationByHandle(file, FileDispositionInfo, &simple, sizeof(simple));
    }
    CloseHandle(file);
    return done;
}

void PrivateFolder::Directory::unlockSub(const fs::path&) const {}

bool PrivateFolder::Directory::moveTo(const fs::path& name, const Directory& other, const fs::path& newName) const {
    return MoveFileExW(at(name).c_str(), other.at(newName).c_str(), 0);
}

#else

OpenFile::~OpenFile() {
    if (handle != -1) {
        ::close(handle);
    }
}
OpenFile::OpenFile(OpenFile&& other) noexcept: handle(std::exchange(other.handle, -1)) {}

auto OpenFile::openChosen(const fs::path& path, std::error_code& error) -> std::optional<OpenFile> {
    // O_NONBLOCK: a pipe would be waited for
    OpenFile file(untilDone([&]() { return ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC); }));
    struct stat info{};
    if (file.handle == -1 || ::fstat(file.handle, &info) != 0) {
        error = lastError();
        return std::nullopt;
    }
    if (!S_ISREG(info.st_mode)) {
        error = refused();
        return std::nullopt;
    }
    return file;
}

auto OpenFile::stamp() const -> std::optional<Stamp> {
    struct stat info{};
    if (::fstat(handle, &info) != 0) {
        return std::nullopt;
    }
#ifdef __APPLE__
    const timespec& time = info.st_mtimespec;
#else
    const timespec& time = info.st_mtim;
#endif
    return Stamp{static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino),
                 static_cast<std::uint64_t>(info.st_size),
                 static_cast<std::int64_t>(time.tv_sec) * 1'000'000'000 + time.tv_nsec};
}

size_t OpenFile::read(std::uint64_t offset, char* to, size_t size, std::error_code& error) const {
    const auto got = untilDone([&]() { return ::pread(handle, to, size, static_cast<off_t>(offset)); });
    if (got == -1) {
        error = lastError();
        return 0;
    }
    return static_cast<size_t>(got);
}

std::error_code OpenFile::append(const char* data, size_t size) const {
    while (size > 0) {
        const auto written = untilDone([&]() { return ::write(handle, data, size); });
        if (written == -1) {
            return lastError();
        }
        data += written;
        size -= static_cast<size_t>(written);
    }
    return {};
}

auto PrivateFolder::Directory::openAt(int folder, const char* name) -> std::unique_ptr<Directory> {
    const int fd = untilDone([&]() { return ::openat(folder, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC); });
    return fd == -1 ? nullptr : std::unique_ptr<Directory>(new Directory(fd));
}

auto PrivateFolder::Directory::open(const fs::path& path) -> std::unique_ptr<Directory> {
    return openAt(AT_FDCWD, path.c_str());
}
PrivateFolder::Directory::~Directory() { ::close(fd); }

auto PrivateFolder::Directory::sub(const fs::path& name) const -> std::unique_ptr<Directory> {
    return openAt(fd, name.c_str());
}
bool PrivateFolder::Directory::makeSub(const fs::path& name) const {
    return ::mkdirat(fd, name.c_str(), 0700) == 0 || errno == EEXIST;
}

auto PrivateFolder::Directory::file(const fs::path& name, bool write, std::error_code& error) const
        -> std::optional<OpenFile> {
    const int flags = (write ? O_WRONLY | O_APPEND | O_CREAT : O_RDONLY) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    const int opened = untilDone([&]() { return ::openat(fd, name.c_str(), flags, 0600); });
    if (opened == -1) {
        error = errno != ELOOP ? lastError() : write ? refused() : notThere();
        return std::nullopt;
    }
    OpenFile file(opened);
    struct stat info{};
    if (::fstat(opened, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1) {
        error = write ? refused() : notThere();
        return std::nullopt;
    }
    return file;
}

auto PrivateFolder::Directory::entries() const -> std::vector<Entry> {
    std::vector<Entry> result;
    // Opened again: the position in the folder belongs to what is open
    const int own = untilDone([&]() { return ::openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC); });
    DIR* const folder = own == -1 ? nullptr : ::fdopendir(own);
    if (!folder) {
        if (own != -1) {
            ::close(own);
        }
        return result;
    }
    while (const dirent* entry = ::readdir(folder)) {
        const std::string_view name = entry->d_name;
        struct stat info{};
        if (name == "." || name == ".." || ::fstatat(own, entry->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        result.push_back({fs::path(name), S_ISDIR(info.st_mode)                       ? Kind::FOLDER :
                                          S_ISREG(info.st_mode) && info.st_nlink == 1 ? Kind::FILE :
                                                                                        Kind::OTHER});
    }
    ::closedir(folder);
    return result;
}

bool PrivateFolder::Directory::remove(const fs::path& name) const {
    return ::unlinkat(fd, name.c_str(), 0) == 0 || ::unlinkat(fd, name.c_str(), AT_REMOVEDIR) == 0;
}

void PrivateFolder::Directory::unlockSub(const fs::path& name) const {
    (void)!::fchmodat(fd, name.c_str(), 0700, AT_SYMLINK_NOFOLLOW);
}

bool PrivateFolder::Directory::moveTo(const fs::path& name, const Directory& other, const fs::path& newName) const {
    return ::renameat(fd, name.c_str(), other.fd, newName.c_str()) == 0;
}

#endif

void PrivateFolder::Directory::clear() const {
    // Folders inside of others are moved up here first. So it does not matter how deep they are: an archive can have
    // more of them in each other than files can be open
    const std::string prefix = randomName() + '-';
    size_t moved = 0;
    bool progress = true;
    for (int round = 0; progress && round < MAX_ROUNDS; ++round) {
        progress = false;
        for (const Entry& entry: entries()) {
            if (remove(entry.name)) {
                progress = true;
                continue;
            }
            if (entry.kind != Kind::FOLDER) {
                continue;
            }
            unlockSub(entry.name);
            if (const auto folder = sub(entry.name)) {
                for (const Entry& inner: folder->entries()) {
                    if (folder->remove(inner.name)) {
                        progress = true;
                    } else if (inner.kind == Kind::FOLDER) {
                        folder->unlockSub(inner.name);  // Or it cannot be moved
                        progress = folder->moveTo(inner.name, *this, prefix + std::to_string(moved++)) || progress;
                    }
                }
            }
            progress = remove(entry.name) || progress;
        }
    }
}

PrivateFolder::PrivateFolder(fs::path folder, std::unique_ptr<Directory> root, FileLock lock):
        folder(std::move(folder)), root(std::move(root)), lock(std::move(lock)) {}

auto PrivateFolder::create(const fs::path& parent, std::error_code& error) -> std::unique_ptr<PrivateFolder> {
    fs::create_directories(parent, error);
    if (error) {
        return nullptr;
    }
    const std::string name = PREFIX + randomName();
    const fs::path folder = fs::absolute(parent) / name;
    // First: without its lock it would look like one which was left behind
    auto lock = FileLock::tryAcquire(parent / (name + LOCK_EXTENSION));
    if (!lock) {
        error = std::make_error_code(std::errc::no_lock_available);
        return nullptr;
    }
#ifdef _WIN32
    const bool made = CreateDirectoryW(longPath(folder).c_str(), nullptr);  // Below the folders of this user
#else
    const bool made = ::mkdir(folder.c_str(), 0700) == 0;
#endif
    error = made ? std::error_code() : lastError();
    auto root = made ? Directory::open(folder) : nullptr;
    if (!root) {
        if (made) {
            error = lastError();
            remove(folder);
        }
        std::move(*lock).remove();
        return nullptr;
    }
    return std::unique_ptr<PrivateFolder>(new PrivateFolder(folder, std::move(root), std::move(*lock)));
}

PrivateFolder::~PrivateFolder() {
    root.reset();  // Or Windows does not delete it
    if (!remove(folder)) {
        g_warning("Could not delete %s: the next start tries it again", char_cast(folder.u8string().c_str()));
    }
    std::move(lock).remove();
}

bool PrivateFolder::remove(const fs::path& folder) {
    const auto parent = Directory::open(folder.parent_path());
    if (!parent) {
        return false;
    }
    const fs::path name = folder.filename();
    for (int i = 0; i < REMOVE_TRIES; ++i) {
        if (i > 0) {
            std::this_thread::sleep_for(REMOVE_PAUSE);
        }
        std::error_code ec;
        if (parent->remove(name) || !fs::exists(fs::symlink_status(folder, ec))) {
            return true;
        }
        parent->unlockSub(name);
        if (const auto inside = parent->sub(name)) {
            inside->clear();
        }
        if (parent->remove(name)) {
            return true;
        }
    }
    return false;
}

void PrivateFolder::removeLeftovers(const fs::path& parent) {
    std::set<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path file = it->path().filename();
        // Also a lock without a folder: its program was killed right before it made the folder, or after deleting it
        const auto name = toName(file.extension() == LOCK_EXTENSION ? file.stem() : file);
        if (name && name->starts_with(PREFIX)) {
            names.insert(*name);
        }
    }
    for (const std::string& name: names) {
        auto lock = FileLock::tryAcquire(parent / (name + LOCK_EXTENSION));
        if (!lock) {
            continue;  // Its program is running
        }
        if (!remove(parent / name)) {
            g_warning("Could not delete %s", name.c_str());
        }
        std::move(*lock).remove();
    }
}

fs::path PrivateFolder::pathOf(std::string_view name) const { return folder / toPath(name); }

auto PrivateFolder::open(std::string_view name, std::error_code& error) const -> std::optional<OpenFile> {
    return openFile(name, false, error);
}
auto PrivateFolder::openForWriting(std::string_view name, std::error_code& error) const -> std::optional<OpenFile> {
    return openFile(name, true, error);
}

auto PrivateFolder::openFile(std::string_view name, bool write, std::error_code& error) const
        -> std::optional<OpenFile> {
    const std::vector<fs::path> parts = partsOf(name);
    std::vector<std::unique_ptr<Directory>> way;
    const Directory* last = root.get();
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        if (write && !last->makeSub(parts[i])) {
            error = lastError();
            return std::nullopt;
        }
        auto next = last->sub(parts[i]);
        if (!next) {
            error = write ? refused() : notThere();
            return std::nullopt;
        }
#ifndef _WIN32
        way.clear();  // There they stay open until the file is: that keeps them in their place
#endif
        last = way.emplace_back(std::move(next)).get();
    }
    if (parts.empty()) {
        error = write ? refused() : notThere();
        return std::nullopt;
    }
    auto file = last->file(parts.back(), write, error);
#ifdef _WIN32
    if (file && !root->isAt(file->handle, parts)) {
        error = write ? refused() : notThere();
        return std::nullopt;
    }
#endif
    return file;
}

std::vector<std::string> PrivateFolder::list(const std::atomic<bool>& stop) const {
    std::vector<std::string> files;
    std::vector<std::string> folders{""};
    std::unique_ptr<Directory> opened;
    std::string openedName;
    while (!folders.empty() && !stop) {
        const std::string folder = std::move(folders.back());
        folders.pop_back();
        // From the top, unless it is in the one before: with one left open for each level there could be too many
        const size_t slash = folder.rfind('/');
        const bool isBelow = opened && slash != std::string::npos && folder.compare(0, slash, openedName) == 0;
        const Directory* current = isBelow ? opened.get() : root.get();
        const std::string_view way = isBelow ? std::string_view(folder).substr(slash + 1) : folder;
        for (const fs::path& part: way.empty() ? std::vector<fs::path>() : partsOf(way)) {
            opened = current->sub(part);
            current = opened.get();
            if (!current) {
                break;
            }
        }
        if (!current) {
            continue;
        }
        openedName = folder;
        for (const auto& entry: current->entries()) {
            const auto last = toName(entry.name);
            if (!last || entry.kind == Directory::Kind::OTHER) {
                continue;
            }
            std::string name = folder.empty() ? *last : folder + '/' + *last;
            if (entry.kind == Directory::Kind::FOLDER) {
                folders.push_back(std::move(name));
                continue;
            }
#ifdef _WIN32
            // Here the search does not tell whether a file has a second name
            std::error_code ec;
            if (!current->file(entry.name, false, ec) && ec == std::errc::no_such_file_or_directory) {
                continue;
            }
#endif
            files.push_back(std::move(name));
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

}  // namespace xoj::util
