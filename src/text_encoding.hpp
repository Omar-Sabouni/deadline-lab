#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace deadlinelab::detail {

inline bool is_valid_utf8(std::string_view value) {
    const auto continuation = [&](std::size_t index) {
        if (index >= value.size()) {
            return false;
        }
        const auto byte = static_cast<unsigned char>(value[index]);
        return byte >= 0x80U && byte <= 0xbfU;
    };

    for (std::size_t index = 0; index < value.size();) {
        const auto lead = static_cast<unsigned char>(value[index]);
        if (lead <= 0x7fU) {
            ++index;
            continue;
        }
        if (lead >= 0xc2U && lead <= 0xdfU) {
            if (!continuation(index + 1)) {
                return false;
            }
            index += 2;
            continue;
        }
        if (lead >= 0xe0U && lead <= 0xefU) {
            if (index + 2 >= value.size() || !continuation(index + 2)) {
                return false;
            }
            const auto second = static_cast<unsigned char>(value[index + 1]);
            const bool second_valid =
                lead == 0xe0U ? second >= 0xa0U && second <= 0xbfU
                : lead == 0xedU ? second >= 0x80U && second <= 0x9fU
                               : second >= 0x80U && second <= 0xbfU;
            if (!second_valid) {
                return false;
            }
            index += 3;
            continue;
        }
        if (lead >= 0xf0U && lead <= 0xf4U) {
            if (index + 3 >= value.size() || !continuation(index + 2) ||
                !continuation(index + 3)) {
                return false;
            }
            const auto second = static_cast<unsigned char>(value[index + 1]);
            const bool second_valid =
                lead == 0xf0U ? second >= 0x90U && second <= 0xbfU
                : lead == 0xf4U ? second >= 0x80U && second <= 0x8fU
                               : second >= 0x80U && second <= 0xbfU;
            if (!second_valid) {
                return false;
            }
            index += 4;
            continue;
        }
        return false;
    }
    return true;
}

inline std::string json_escape(std::string_view value) {
    if (!is_valid_utf8(value)) {
        throw std::invalid_argument("JSON text must be valid UTF-8");
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    for (const char raw_character : value) {
        const auto character = static_cast<unsigned char>(raw_character);
        switch (character) {
        case '"':
            output << "\\\"";
            break;
        case '\\':
            output << "\\\\";
            break;
        case '\b':
            output << "\\b";
            break;
        case '\f':
            output << "\\f";
            break;
        case '\n':
            output << "\\n";
            break;
        case '\r':
            output << "\\r";
            break;
        case '\t':
            output << "\\t";
            break;
        default:
            if (character < 0x20U) {
                output << "\\u" << std::hex << std::setw(4)
                       << std::setfill('0')
                       << static_cast<unsigned int>(character) << std::dec;
            } else {
                output << static_cast<char>(character);
            }
        }
    }
    return output.str();
}

inline std::string path_utf8(const std::filesystem::path& path) {
    const auto encoded = path.u8string();
    return std::string(reinterpret_cast<const char*>(encoded.data()),
                       encoded.size());
}

inline bool is_terminal_format_control(char32_t code_point) {
    return (code_point <= 0x1fU) ||
           (code_point >= 0x7fU && code_point <= 0x9fU) ||
           code_point == 0x061cU ||
           (code_point >= 0x200bU && code_point <= 0x200fU) ||
           (code_point >= 0x2028U && code_point <= 0x202eU) ||
           (code_point >= 0x2060U && code_point <= 0x206fU) ||
           code_point == 0xfeffU;
}

inline std::string terminal_hex_escape(char32_t code_point) {
    std::ostringstream escaped;
    escaped.imbue(std::locale::classic());
    escaped << "\\u{" << std::uppercase << std::hex
            << static_cast<std::uint32_t>(code_point) << '}';
    return escaped.str();
}

// Human-readable output must not allow task names or paths to inject terminal
// commands, erase prior output, or visually reorder surrounding text. JSON and
// CSV serializers intentionally retain the original structured value.
inline std::string escape_terminal_text(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (std::size_t index = 0; index < value.size();) {
        const auto lead = static_cast<unsigned char>(value[index]);
        std::size_t width = 1;
        char32_t code_point = lead;
        if (lead >= 0xc2U && lead <= 0xdfU && index + 1 < value.size()) {
            width = 2;
            code_point = static_cast<char32_t>(lead & 0x1fU) << 6U;
            code_point |= static_cast<unsigned char>(value[index + 1]) & 0x3fU;
        } else if (lead >= 0xe0U && lead <= 0xefU &&
                   index + 2 < value.size()) {
            width = 3;
            code_point = static_cast<char32_t>(lead & 0x0fU) << 12U;
            code_point |= static_cast<char32_t>(
                              static_cast<unsigned char>(value[index + 1]) &
                              0x3fU)
                          << 6U;
            code_point |= static_cast<unsigned char>(value[index + 2]) & 0x3fU;
        } else if (lead >= 0xf0U && lead <= 0xf4U &&
                   index + 3 < value.size()) {
            width = 4;
            code_point = static_cast<char32_t>(lead & 0x07U) << 18U;
            code_point |= static_cast<char32_t>(
                              static_cast<unsigned char>(value[index + 1]) &
                              0x3fU)
                          << 12U;
            code_point |= static_cast<char32_t>(
                              static_cast<unsigned char>(value[index + 2]) &
                              0x3fU)
                          << 6U;
            code_point |= static_cast<unsigned char>(value[index + 3]) & 0x3fU;
        } else if (lead >= 0x80U) {
            std::ostringstream byte_escape;
            byte_escape << "\\x" << std::uppercase << std::hex << std::setw(2)
                        << std::setfill('0') << static_cast<unsigned int>(lead);
            escaped += byte_escape.str();
            ++index;
            continue;
        }

        if (is_terminal_format_control(code_point)) {
            switch (code_point) {
            case '\n':
                escaped += "\\n";
                break;
            case '\r':
                escaped += "\\r";
                break;
            case '\t':
                escaped += "\\t";
                break;
            default:
                escaped += terminal_hex_escape(code_point);
                break;
            }
        } else {
            escaped.append(value.substr(index, width));
        }
        index += width;
    }
    return escaped;
}

inline std::filesystem::path resolve_output_destination(
    const std::filesystem::path& requested) {
    std::error_code error;
    auto current = std::filesystem::absolute(requested, error);
    if (error) {
        current = requested;
    }
    for (int depth = 0; depth < 40; ++depth) {
        error.clear();
        const auto parent = std::filesystem::weakly_canonical(
            current.parent_path(), error);
        if (!error && !parent.empty()) {
            current = parent / current.filename();
        }

        error.clear();
        const auto status = std::filesystem::symlink_status(current, error);
        if (error || !std::filesystem::is_symlink(status)) {
            return current.lexically_normal();
        }
        error.clear();
        const auto target = std::filesystem::read_symlink(current, error);
        if (error) {
            throw std::runtime_error("cannot resolve output symbolic link '" +
                                     requested.string() + "': " +
                                     error.message());
        }
        current = target.is_absolute() ? target : current.parent_path() / target;
    }
    throw std::invalid_argument("too many symbolic links while resolving output '" +
                                requested.string() + "'");
}

inline std::filesystem::path unique_sibling_path(
    const std::filesystem::path& destination, std::string_view marker) {
    static std::atomic<std::uint64_t> sequence{0};
    const auto stamp = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    for (std::uint64_t attempt = 0; attempt < 1000; ++attempt) {
        auto candidate = destination;
        candidate += "." + std::string(marker) + "-" +
                     std::to_string(stamp) + "-" +
                     std::to_string(sequence.fetch_add(1)) + "-" +
                     std::to_string(attempt);
        std::error_code error;
        if (!std::filesystem::exists(candidate, error) && !error) {
            return candidate;
        }
    }
    throw std::runtime_error("cannot allocate a temporary output beside '" +
                             destination.string() + "'");
}

inline void write_text_file_atomically(const std::filesystem::path& requested,
                                       std::string_view contents,
                                       std::string_view description) {
    if (requested.empty()) {
        throw std::invalid_argument(std::string(description) +
                                    " path must not be empty");
    }
    std::error_code error;
    const auto requested_parent = requested.parent_path();
    if (!requested_parent.empty()) {
        std::filesystem::create_directories(requested_parent, error);
        if (error) {
            throw std::runtime_error("cannot create output directory '" +
                                     requested_parent.string() + "': " +
                                     error.message());
        }
    }

    const auto destination = resolve_output_destination(requested);
    const auto temporary = unique_sibling_path(destination, "tmp");
    try {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.imbue(std::locale::classic());
        if (!output) {
            throw std::runtime_error("cannot open temporary " +
                                     std::string(description) + " file beside '" +
                                     requested.string() + "'");
        }
        output.write(contents.data(),
                     static_cast<std::streamsize>(contents.size()));
        output.close();
        if (!output) {
            throw std::runtime_error("failed while writing " +
                                     std::string(description) + " '" +
                                     requested.string() + "'");
        }

        error.clear();
        std::filesystem::rename(temporary, destination, error);
        if (!error) {
            return;
        }

        // C++ rename atomically replaces an existing file on POSIX. Windows
        // does not provide that guarantee through std::filesystem, so preserve
        // the prior artifact with a rollback-capable sibling backup.
        error.clear();
        if (!std::filesystem::exists(destination, error) || error) {
            throw std::runtime_error("cannot replace " +
                                     std::string(description) + " '" +
                                     requested.string() + "': " +
                                     error.message());
        }
        const auto backup = unique_sibling_path(destination, "previous");
        std::filesystem::rename(destination, backup, error);
        if (error) {
            throw std::runtime_error("cannot preserve existing " +
                                     std::string(description) + " '" +
                                     requested.string() + "': " +
                                     error.message());
        }
        std::filesystem::rename(temporary, destination, error);
        if (error) {
            std::error_code restore_error;
            std::filesystem::rename(backup, destination, restore_error);
            throw std::runtime_error("cannot replace " +
                                     std::string(description) + " '" +
                                     requested.string() + "': " +
                                     error.message());
        }
        std::filesystem::remove(backup, error);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

} // namespace deadlinelab::detail
