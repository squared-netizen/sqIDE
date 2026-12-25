// sqterm: unpacking a package (12.5). Shared by the app (prefix.cpp, at
// first start) and pkg (sq_app/pkg/pkg.cpp, in the shell).
//
// This file is YOURS (ownership class: seeded, sqterm's own).
//
// The reader takes what packages/build.sh writes (ustar: regular files,
// directories, symbolic and hard links; names under 255 bytes), compressed
// with zstd or plain (what pkg backup writes), and nothing that would leave
// the prefix (an absolute name, a ".."). SQ-INF/, the package's manifest,
// goes to a directory of the caller's choosing.
//
// Packages are built for one folder, and some keep it: zsh's /etc/zshrc,
// git's exec path, tic's terminfo, #! lines. The package's manifest names
// that folder (consumers.sqterm.built_prefix; a manifest without it was built
// for sqterm's, built_prefix()). Unpacked into an app's folder that differs,
// each file is rewritten to the app's once it has landed (relocate): text
// whole, a program in place, each C string holding the folder ended early
// with NULs, so nothing in the program moves. That needs the app's folder no
// longer than the one built for, and strings not sharing bytes, which lld
// does only with -O2 (packages link without it).
//
// A manifest that lists the files holding the folder (holds_prefix) lets
// the app check only those at each start (repair_prefix): a package an
// older unpacker left unrewritten mends itself
// (docs/plans/packages-for-every-app.md, step 5).
//
// Memory, while it unpacks: zstd's decoder (about 100 KB) and its window
// (packages/build.sh compresses with a 1 MB window), 64 KB in and 128 KB out,
// freed when it is done. Nothing after.
//
// sqterm.unpack's (unpack.cppm), which names no standard type: the app
// imports it, and so does pkg, whose own file is built from the standard
// headers.

module;

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <dirent.h>

#include "zstd.h"

module sqterm.unpack;

import std;
import sq.data;

namespace sqterm {

namespace {

/// The largest window the archives may ask for (2^21 bytes, 2 MB): what the
/// decoder allocates is bounded, whatever a damaged archive says.
constexpr int window_log_max = 21;

constexpr std::size_t in_bytes = std::size_t{64} * 1024;
constexpr std::size_t out_bytes = std::size_t{128} * 1024;

[[nodiscard]] std::string errno_text(std::string_view what, std::string_view path) {
    std::string out(what);
    out += ' ';
    out += path;
    out += ": ";
    out += strerror(errno);
    return out;
}

/// `text` with every `from` replaced by `to`.
[[nodiscard]] std::string replaced(std::string_view text, std::string_view from,
                                   std::string_view to) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t at = 0;;) {
        const std::size_t hit = text.find(from, at);
        if (hit == std::string_view::npos) {
            out += text.substr(at);
            return out;
        }
        out += text.substr(at, hit - at);
        out += to;
        at = hit + from.size();
    }
}

/// Which folder a path names: its nearest existing folder's device and
/// inode, and the rest of the path below that as it is. A prefix not made
/// yet (the first start) compares too; and two names of one folder compare
/// equal whether one is a symbolic link to the other or both are mounts of
/// it (Android 11's app data isolation mounts /data/user/0/<app> and
/// /data/data/<app> each on its own: realpath tells them apart, stat does not).
struct Place {
    bool found = false;
    dev_t device = 0;
    ino_t inode = 0;
    std::string rest;
    [[nodiscard]] bool operator==(const Place&) const = default;
};

[[nodiscard]] Place place_of(std::string path) {
    std::string rest;
    while (!path.empty()) {
        struct stat st{};
        if (::stat(path.c_str(), &st) == 0) {
            return {.found = true, .device = st.st_dev, .inode = st.st_ino, .rest = rest};
        }
        const std::size_t slash = path.rfind('/');
        if (slash == std::string::npos) {
            break;
        }
        rest = path.substr(slash) + rest;
        path.erase(slash);
    }
    return {};
}

[[nodiscard]] bool same_place(const std::string& a, const std::string& b) {
    const Place here = place_of(a);
    return here.found && here == place_of(b);
}

/// sqterm's folder, backwards (built_prefix(): why).
constexpr std::string_view built_backwards = "rsu/selif/mretqs.derauqs.ved/atad/atad/";

/// The folder an app's files are rewritten to: `prefix` without a final
/// slash, and /data/user/0/<app>/... as /data/data/<app>/..., the same folder
/// for the phone's owner and shorter.
[[nodiscard]] std::string app_folder(std::string_view prefix) {
    std::string p(prefix);
    while (p.size() > 1 && p.back() == '/') {
        p.pop_back();
    }
    constexpr std::string_view user0 = "/data/user/0/";
    if (p.starts_with(user0)) {
        const std::string data = "/data/data/" + p.substr(user0.size());
        if (same_place(data, p)) {
            p = data;
        }
    }
    return p;
}

/// What a package's files are rewritten to in `prefix`: the app's folder,
/// or nothing when that is the folder it was built for (by any name).
[[nodiscard]] std::string relocation_target(std::string_view prefix, std::string_view from) {
    std::string to = app_folder(prefix);
    if (to == from || same_place(to, std::string(from))) {
        return {};
    }
    return to;
}

/// The folder a package was built for, from its manifest: built_prefix, or
/// sqterm's (built_prefix()) for a manifest from before it named one.
[[nodiscard]] std::string built_for(const sq::data::JsonValue& manifest) {
    const sq::data::JsonValue* consumers = manifest.find("consumers");
    const sq::data::JsonValue* sqterm = consumers != nullptr ? consumers->find("sqterm") : nullptr;
    const sq::data::JsonValue* built = sqterm != nullptr ? sqterm->find("built_prefix") : nullptr;
    const std::string* text = built != nullptr ? built->string_if() : nullptr;
    return text != nullptr && text->starts_with('/') ? *text : std::string(built_prefix());
}

[[nodiscard]] std::optional<std::string> read_whole(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return std::nullopt;
    }
    std::string data;
    std::array<char, 16384> buffer{};
    for (;;) {
        const ssize_t n = ::read(fd, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        data.append(buffer.data(), static_cast<std::size_t>(n));
    }
    ::close(fd);
    return data;
}

/// What relocate did: whether the file held `from`, and why it failed.
struct Rewrite {
    bool held = false;
    std::string error;
};

[[nodiscard]] Rewrite relocate(const std::string& path, std::string_view from, std::string_view to) {
    Rewrite done;
    const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        done.error = errno_text("cannot open", path);
        return done;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0) {
        ::close(fd);
        return done;
    }
    const auto size = static_cast<std::size_t>(st.st_size);
    void* map = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        done.error = errno_text("cannot map", path);
        ::close(fd);
        return done;
    }
    char* const data = static_cast<char*>(map);
    const std::string_view all(data, size);
    std::string& error = done.error;
    done.held = all.find(from) != std::string_view::npos;
    if (!done.held) {
        // Most files: nothing to do.
    } else if (all.substr(0, 8192).find('\0') != std::string_view::npos) {
        // A binary: each C string holding the prefix, rewritten in place.
        if (to.size() > from.size()) {
            error =
                path + ": cannot relocate a program to a longer folder (" + std::string(to) + ")";
        }
        for (std::size_t at = all.find(from); error.empty() && at != std::string_view::npos;) {
            std::size_t end = all.find('\0', at);
            if (end == std::string_view::npos) {
                end = size;
            }
            const std::string now = replaced(all.substr(at, end - at), from, to);
            std::memcpy(data + at, now.data(), now.size());
            std::memset(data + at + now.size(), 0, end - at - now.size());
            at = all.find(from, end);
        }
        if (error.empty() && ::msync(map, size, MS_SYNC) != 0) {
            error = errno_text("cannot write", path);
        }
    } else {
        // Text (a script, a #! line, a .pc, a .cfg): rewritten whole.
        const std::string now = replaced(all, from, to);
        const std::string part = path + ".relocating";
        const int out =
            ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, st.st_mode & 07777U);
        bool ok = out >= 0;
        for (std::size_t done = 0; ok && done < now.size();) {
            const ssize_t n = ::write(out, now.data() + done, now.size() - done);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            ok = n > 0;
            done += ok ? static_cast<std::size_t>(n) : 0;
        }
        if (out >= 0) {
            ok = ::fchmod(out, st.st_mode & 07777U) == 0 && ::close(out) == 0 && ok;
        }
        if (!ok || ::rename(part.c_str(), path.c_str()) != 0) {
            error = errno_text("cannot rewrite", path);
            static_cast<void>(::unlink(part.c_str()));
        }
    }
    ::munmap(map, size);
    ::close(fd);
    return done;
}

/// `path`'s parents, made as needed (0755).
[[nodiscard]] bool make_parents(std::string& path) {
    for (std::size_t slash = path.find('/', 1); slash != std::string::npos;
         slash = path.find('/', slash + 1)) {
        path[slash] = '\0';
        const bool made = mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
        path[slash] = '/';
        if (!made) {
            return false;
        }
    }
    return true;
}

/// An octal field of a tar header: digits, ended by a space or a NUL.
[[nodiscard]] std::optional<std::uint64_t> octal(std::span<const char> field) noexcept {
    std::uint64_t value = 0;
    bool digits = false;
    for (const char c : field) {
        if (c >= '0' && c <= '7') {
            value = (value * 8) + static_cast<std::uint64_t>(c - '0');
            digits = true;
        } else if (c == ' ' || c == '\0') {
            if (digits) {
                break;
            }
        } else {
            return std::nullopt;
        }
    }
    return value;
}

/// A NUL-ended (or full) field as text.
[[nodiscard]] std::string_view field_text(std::span<const char> field) noexcept {
    const auto end = std::find(field.begin(), field.end(), '\0');
    return {field.data(), static_cast<std::size_t>(end - field.begin())};
}

/// A name the archive may give: relative, no "..", no empty part.
[[nodiscard]] bool safe_name(std::string_view name) noexcept {
    if (name.empty() || name.front() == '/') {
        return false;
    }
    std::size_t start = 0;
    while (start < name.size()) {
        std::size_t end = name.find('/', start);
        if (end == std::string_view::npos) {
            end = name.size();
        }
        const std::string_view part = name.substr(start, end - start);
        if (part == ".." || (part.empty() && end != name.size())) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

/// The tar reader: bytes in, files out under `root`. A header block (512
/// bytes), then the entry's data, padded to 512.
class TarWriter {
public:
    TarWriter(std::string_view root, std::string_view meta) : root_(root), meta_(meta) {}
    TarWriter(const TarWriter&) = delete;
    TarWriter& operator=(const TarWriter&) = delete;
    TarWriter(TarWriter&&) = delete;
    TarWriter& operator=(TarWriter&&) = delete;
    ~TarWriter() { close_file(); }

    /// Bytes of the archive, in order. False, with `error()`, on a fault.
    bool feed(std::span<const std::byte> bytes) {
        while (!bytes.empty() && error_.empty()) {
            if (data_left_ > 0 || pad_left_ > 0) {
                bytes = take_data(bytes);
                continue;
            }
            const std::size_t room = header_.size() - header_used_;
            const std::size_t take = std::min(room, bytes.size());
            std::memcpy(header_.data() + header_used_, bytes.data(), take);
            header_used_ += take;
            bytes = bytes.subspan(take);
            if (header_used_ == header_.size()) {
                header_used_ = 0;
                start_entry();
            }
        }
        return error_.empty();
    }

    /// The archive ended: false if it ended inside an entry. Then what it
    /// unpacked is rewritten from the folder its manifest names to the app's.
    [[nodiscard]] bool finish() {
        if (error_.empty() && (data_left_ > 0 || header_used_ != 0)) {
            error_ = "the archive ends inside an entry";
        }
        close_file();
        if (error_.empty()) {
            relocate_all();
        }
        return error_.empty();
    }

    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] std::size_t files() const noexcept { return files_; }

private:
    std::span<const std::byte> take_data(std::span<const std::byte> bytes) {
        if (data_left_ > 0) {
            const auto take =
                static_cast<std::size_t>(std::min<std::uint64_t>(data_left_, bytes.size()));
            if (fd_ >= 0 && !write_all(bytes.first(take))) {
                error_ = errno_text("cannot write", path_);
            }
            data_left_ -= take;
            if (data_left_ == 0) {
                close_file();
            }
            return bytes.subspan(take);
        }
        const auto take =
            static_cast<std::size_t>(std::min<std::uint64_t>(pad_left_, bytes.size()));
        pad_left_ -= take;
        return bytes.subspan(take);
    }

    [[nodiscard]] bool write_all(std::span<const std::byte> bytes) const {
        while (!bytes.empty()) {
            const ssize_t n = ::write(fd_, bytes.data(), bytes.size());
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            bytes = bytes.subspan(static_cast<std::size_t>(n));
        }
        return true;
    }

    void close_file() {
        if (fd_ >= 0) {
            if (::close(fd_) != 0 && error_.empty()) {
                error_ = errno_text("cannot write", path_);
            }
            fd_ = -1;
            // Rewritten once the manifest has said what it was built for.
            if (relocating_ && error_.empty() && data_left_ == 0) {
                written_.push_back(path_);
            }
            relocating_ = false;
        }
    }

    /// The manifest's folder (sqterm's when it names none) rewritten to the
    /// app's in every file and link unpacked, when the two differ.
    void relocate_all() {
        const std::string manifest =
            (meta_.empty() ? root_ + "/SQ-INF" : meta_) + "/manifest.json";
        std::string from(built_prefix());
        if (const auto text = read_whole(manifest)) {
            if (auto parsed = sq::data::parse_json(*text, {.ijson = true}); parsed.has_value()) {
                from = built_for(*parsed);
            }
        }
        const std::string to = relocation_target(root_, from);
        if (to.empty()) {
            return;
        }
        for (const std::string& path : written_) {
            Rewrite done = relocate(path, from, to);
            if (!done.error.empty()) {
                error_ = std::move(done.error);
                return;
            }
        }
        for (const auto& [path, link] : links_) {
            if (link.find(from) == std::string::npos) {
                continue;
            }
            static_cast<void>(::unlink(path.c_str()));
            if (::symlink(replaced(link, from, to).c_str(), path.c_str()) != 0) {
                error_ = errno_text("cannot link", path);
                return;
            }
        }
    }

    void start_entry() {
        const std::span<const char> h(header_.data(), header_.size());
        if (std::all_of(h.begin(), h.end(), [](char c) { return c == '\0'; })) {
            return;  // the two empty blocks that end an archive
        }
        // ustar: name[100] mode[8] uid gid size[12] mtime chksum type link[100]
        // "ustar" ... prefix[155] at 345.
        if (field_text(h.subspan(257, 6)).substr(0, 5) != "ustar") {
            error_ = "not a ustar archive";
            return;
        }
        std::string name(field_text(h.subspan(345, 155)));
        if (!name.empty()) {
            name += '/';
        }
        name += field_text(h.subspan(0, 100));
        while (name.size() > 1 && name.back() == '/') {
            name.pop_back();
        }
        if (name.starts_with("./")) {
            name.erase(0, 2);
        }
        const auto mode = octal(h.subspan(100, 8));
        const auto size = octal(h.subspan(124, 12));
        const char type = h[156];
        const std::string_view link = field_text(h.subspan(157, 100));
        if (!mode || !size) {
            error_ = "a damaged header";
            return;
        }
        if (name == "." || name.empty()) {
            return;
        }
        if (!safe_name(name)) {
            error_ = "a name outside the prefix: " + name;
            return;
        }
        // SQ-INF/ (the package's manifest) goes to `meta`, when given:
        // packages would otherwise write over each other's.
        if (!meta_.empty() && (name == "SQ-INF" || name.starts_with("SQ-INF/"))) {
            if (name == "SQ-INF") {
                return;
            }
            path_ = meta_ + "/" + name.substr(7);
        } else {
            path_ = root_ + "/" + name;
        }
        data_left_ = (type == '0' || type == '\0') ? *size : 0;
        const std::uint64_t padded = (*size + 511) / 512 * 512;
        pad_left_ = (type == '0' || type == '\0') ? padded - *size : padded;
        if (!make_parents(path_)) {
            error_ = errno_text("cannot make the directories of", path_);
            return;
        }
        const auto permissions = static_cast<mode_t>(*mode & 07777U);
        switch (type) {
            case '0':
            case '\0':
                // Unlinked first: a running program cannot be written over
                // (ETXTBSY), and a new file takes the new mode.
                static_cast<void>(::unlink(path_.c_str()));
                fd_ = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, permissions);
                if (fd_ < 0) {
                    error_ = errno_text("cannot create", path_);
                    return;
                }
                relocating_ =
                    !path_.starts_with(meta_.empty() ? root_ + "/SQ-INF/" : meta_ + "/");
                ++files_;
                if (data_left_ == 0) {
                    close_file();
                }
                return;
            case '5':
                if (::mkdir(path_.c_str(), permissions | 0700) != 0 && errno != EEXIST) {
                    error_ = errno_text("cannot make", path_);
                }
                return;
            case '2':
                static_cast<void>(::unlink(path_.c_str()));
                if (::symlink(std::string(link).c_str(), path_.c_str()) != 0) {
                    error_ = errno_text("cannot link", path_);
                }
                if (link.starts_with('/')) {
                    links_.emplace_back(path_, std::string(link));  // relocate_all
                }
                return;
            case '1': {
                // A hard link: a copy of the file it names (Android may
                // refuse the link itself).
                if (!safe_name(link)) {
                    error_ = "a link outside the prefix: " + std::string(link);
                    return;
                }
                const std::string from = root_ + "/" + std::string(link);
                if (!copy_file(from, path_, permissions)) {
                    error_ = errno_text("cannot copy to", path_);
                }
                return;
            }
            default:
                return;  // anything else (a device, a fifo) is not unpacked
        }
    }

    [[nodiscard]] static bool copy_file(const std::string& from, const std::string& to,
                                        mode_t permissions) {
        const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC);
        if (in < 0) {
            return false;
        }
        static_cast<void>(::unlink(to.c_str()));
        const int out = ::open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, permissions);
        bool ok = out >= 0;
        std::array<char, 16384> buffer{};
        while (ok) {
            const ssize_t n = ::read(in, buffer.data(), buffer.size());
            if (n == 0) {
                break;
            }
            ok = n > 0 && ::write(out, buffer.data(), static_cast<std::size_t>(n)) == n;
        }
        ::close(in);
        if (out >= 0) {
            ok = ::close(out) == 0 && ok;
        }
        return ok;
    }

    std::string root_;
    std::string meta_;
    std::vector<std::string> written_;                       // files, for relocate_all
    std::vector<std::pair<std::string, std::string>> links_;  // absolute links: path, target
    bool relocating_ = false;
    std::string path_;
    std::array<char, 512> header_{};
    std::size_t header_used_ = 0;
    std::uint64_t data_left_ = 0;
    std::uint64_t pad_left_ = 0;
    std::size_t files_ = 0;
    int fd_ = -1;
    std::string error_;
};

/// What repair found: the files rewritten, and the first that failed.
struct Repaired {
    long rewritten = 0;
    std::string error;
};

/// One installed package's files mended (repair_package): `meta` holds its
/// manifest.json. Listed (holds_prefix): those files. Not listed (a package
/// from before the list): every file and link once, recorded in `meta`'s
/// `relocated` (the folder, and the manifest's time) so the next start reads
/// one small file; `every` looks at every file whatever is recorded.
[[nodiscard]] Repaired repair(const std::string& prefix, const std::string& meta, bool every) {
    Repaired out;
    const std::string manifest_file = meta + "/manifest.json";
    const auto text = read_whole(manifest_file);
    if (!text) {
        return out;  // no manifest: nothing pkg installed
    }
    auto parsed = sq::data::parse_json(*text, {.ijson = true});
    if (!parsed.has_value()) {
        out.error = manifest_file + ": " + std::string(parsed.error().what());
        return out;
    }
    const std::string from = built_for(*parsed);
    const std::string to = relocation_target(prefix, from);
    if (to.empty()) {
        return out;
    }
    const sq::data::JsonValue* consumers = parsed->find("consumers");
    const sq::data::JsonValue* sqterm = consumers != nullptr ? consumers->find("sqterm") : nullptr;
    const sq::data::JsonValue* holds = sqterm != nullptr ? sqterm->find("holds_prefix") : nullptr;
    const sq::data::JsonValue* files = sqterm != nullptr ? sqterm->find("files") : nullptr;
    const auto fix = [&](const std::string& name) {
        if (name.empty() || name.front() == '/' || name.find("..") != std::string::npos) {
            return;  // a manifest's path stays in the prefix
        }
        const std::string path = prefix + "/" + name;
        struct stat st{};
        if (::lstat(path.c_str(), &st) != 0) {
            return;
        }
        if (S_ISLNK(st.st_mode)) {
            std::array<char, PATH_MAX> link{};
            const ssize_t n = ::readlink(path.c_str(), link.data(), link.size() - 1);
            const std::string target(link.data(), n > 0 ? static_cast<std::size_t>(n) : 0);
            if (!target.starts_with(from)) {
                return;
            }
            if (::unlink(path.c_str()) != 0 ||
                ::symlink((to + target.substr(from.size())).c_str(), path.c_str()) != 0) {
                if (out.error.empty()) {
                    out.error = errno_text("cannot relink", path);
                }
                return;
            }
            ++out.rewritten;
        } else if (S_ISREG(st.st_mode)) {
            Rewrite done = relocate(path, from, to);
            if (!done.error.empty()) {
                if (out.error.empty()) {
                    out.error = std::move(done.error);
                }
            } else if (done.held) {
                ++out.rewritten;
            }
        }
    };
    if (!every && holds != nullptr && holds->object_if() != nullptr) {
        for (const auto& [name, kind] : *holds->object_if()) {
            static_cast<void>(kind);
            fix(name);
        }
        return out;
    }
    // Not listed: once for this manifest and this folder.
    struct stat st{};
    const std::string when = ::stat(manifest_file.c_str(), &st) == 0
                                 ? std::to_string(st.st_mtim.tv_sec) + "." +
                                       std::to_string(st.st_mtim.tv_nsec)
                                 : std::string();
    const std::string record = meta + "/relocated";
    const std::string mark = to + "\n" + when + "\n";
    if (!every && read_whole(record) == mark) {
        return out;
    }
    if (files != nullptr && files->array_if() != nullptr) {
        for (const sq::data::JsonValue& f : *files->array_if()) {
            if (const std::string* name = f.string_if()) {
                fix(*name);
            }
        }
    }
    if (out.error.empty()) {
        const int fd = ::open(record.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            const bool written = ::write(fd, mark.data(), mark.size()) == static_cast<ssize_t>(mark.size());
            if (::close(fd) != 0 || !written) {
                static_cast<void>(::unlink(record.c_str()));
            }
        }
    }
    return out;
}

void copy_out(const std::string& text, char* out, unsigned long out_size) {
    if (out != nullptr && out_size > 0) {
        std::snprintf(out, out_size, "%s", text.c_str());
    }
}

}  // namespace

std::string unpack(std::string_view archive, std::string_view prefix, std::string_view meta) {
    const std::string path(archive);
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return errno_text("cannot open", path);
    }
    ZSTD_DStream* stream = ZSTD_createDStream();
    if (stream == nullptr) {
        ::close(fd);
        return "no memory for the decoder";
    }
    static_cast<void>(ZSTD_DCtx_setParameter(stream, ZSTD_d_windowLogMax, window_log_max));
    const auto in_buffer = std::make_unique_for_overwrite<std::byte[]>(in_bytes);
    const auto out_buffer = std::make_unique_for_overwrite<std::byte[]>(out_bytes);
    TarWriter tar(prefix, meta);
    // zstd's magic (28 b5 2f fd) or a plain tar (pkg backup writes one).
    bool plain = false;
    {
        std::array<unsigned char, 4> magic{};
        plain = ::pread(fd, magic.data(), magic.size(), 0) == 4 &&
                magic != std::array<unsigned char, 4>{0x28, 0xb5, 0x2f, 0xfd};
    }
    std::string error;
    std::size_t last = 1;  // what the decoder said it wants: 0 at a frame's end
    for (;;) {
        const ssize_t got = ::read(fd, in_buffer.get(), in_bytes);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            error = errno_text("cannot read", path);
            break;
        }
        if (got == 0) {
            if (last != 0) {
                error = "the archive is cut short";
            }
            break;
        }
        if (plain) {
            if (!tar.feed({in_buffer.get(), static_cast<std::size_t>(got)})) {
                error = tar.error();
                break;
            }
            last = 0;
            continue;
        }
        ZSTD_inBuffer in{in_buffer.get(), static_cast<std::size_t>(got), 0};
        // Until the input is used and the output did not fill: a full
        // output may mean more is waiting in the decoder.
        bool full = true;
        while (error.empty() && (in.pos < in.size || full)) {
            ZSTD_outBuffer out{out_buffer.get(), out_bytes, 0};
            last = ZSTD_decompressStream(stream, &out, &in);
            if (ZSTD_isError(last) != 0U) {
                error = "the archive is damaged (zstd error " +
                        std::to_string(static_cast<int>(ZSTD_getErrorCode(last))) + ")";
                break;
            }
            full = out.pos == out_bytes;
            if (!tar.feed({out_buffer.get(), out.pos})) {
                error = tar.error();
            }
        }
        if (!error.empty()) {
            break;
        }
    }
    ZSTD_freeDStream(stream);
    ::close(fd);
    if (!tar.finish() && error.empty()) {
        error = tar.error();
    }
    return error;
}

const char* built_prefix() noexcept {
    static const std::string built(built_backwards.rbegin(), built_backwards.rend());
    return built.c_str();
}

int relocation_of(const char* prefix, const char* from, char* out, unsigned long out_size) {
    const std::string to = relocation_target(prefix != nullptr ? prefix : "",
                                             from != nullptr && *from != '\0' ? from : built_prefix());
    copy_out(to, out, out_size);
    return to.empty() ? 0 : 1;
}

int relocate_file(const char* path, const char* from, const char* to, char* error,
                  unsigned long error_size) {
    const Rewrite done = relocate(path, from, to);
    copy_out(done.error, error, error_size);
    return !done.error.empty() ? -1 : (done.held ? 1 : 0);
}

long repair_package(const char* prefix, const char* meta, int every, char* error,
                    unsigned long error_size) {
    const Repaired done = repair(app_folder(prefix), meta, every != 0);
    copy_out(done.error, error, error_size);
    return done.error.empty() ? done.rewritten : -1;
}

long repair_prefix(const char* prefix, char* error, unsigned long error_size) {
    const std::string root = app_folder(prefix);
    const std::string records = root + "/var/lib/sqterm/pkg";
    long rewritten = 0;
    std::string first;
    if (DIR* dir = ::opendir(records.c_str())) {
        while (const dirent* entry = ::readdir(dir)) {
            const std::string_view name = entry->d_name;
            if (name.empty() || name.front() == '.') {
                continue;
            }
            const Repaired done = repair(root, records + "/" + std::string(name), false);
            rewritten += done.rewritten;
            if (first.empty() && !done.error.empty()) {
                first = std::string(name) + ": " + done.error;
            }
        }
        ::closedir(dir);
    }
    copy_out(first, error, error_size);
    return first.empty() ? rewritten : -1;
}

int unpack_archive(const char* archive, const char* prefix, const char* meta, char* error,
                   unsigned long error_size) {
    const std::string failed = unpack(archive, prefix, meta != nullptr ? meta : "");
    if (error != nullptr && error_size > 0) {
        std::snprintf(error, error_size, "%s", failed.c_str());
    }
    return failed.empty() ? 0 : 1;
}

}  // namespace sqterm
