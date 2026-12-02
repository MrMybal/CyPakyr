// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// cypakyr_cli: pack | patch | unpack | list | verify | diff | info
#include "cypakyr/CyPakyr.h"
#include "Trace.h"
#if CYPAKYR_TRACE_ENABLED
#include <CyInsightLib/CyInsight.hpp>
#endif

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

using namespace cypakyr;

namespace {

int usage() {
    std::cerr << "cypakyr_cli " << CYPAKYR_VERSION_STRING << " — .cypak archive tool\n"
              << "Usage:\n"
              << "  cypakyr_cli pack   <srcDir> <out.cypak> [--align N] [--no-dedup] [--prefix P]\n"
              << "  cypakyr_cli patch  <srcDir> <out.cypak> --base <layer.cypak> [--base ...] [--align N]\n"
              << "  cypakyr_cli unpack <in.cypak> <outDir>\n"
              << "  cypakyr_cli list   <in.cypak>\n"
              << "  cypakyr_cli verify <in.cypak>\n"
              << "  cypakyr_cli diff   <from.cypak> <to.cypak>\n"
              << "  cypakyr_cli info   <in.cypak>\n"
              << "  Add --trace <capture.cytrace> to a command (CYPAKYR_TRACE=ON builds).\n";
    return 2;
}

int fail(const Status& st) {
    std::cerr << "error: " << st.toString() << "\n";
    return 1;
}

std::filesystem::path toPath(std::string_view arg) {
    std::u8string u8;
    for (char c : arg) {
        u8.push_back(static_cast<char8_t>(c));
    }
    return std::filesystem::path(u8);
}

struct Args {
    std::vector<std::string> positional;
    std::vector<std::string> bases;
    std::uint32_t align = pak::kDefaultAlignment;
    bool dedup = true;
    std::string prefix;
    std::string traceFile;
    bool ok = true;
};

Args parseArgs(int argc, char** argv, int from) {
    Args a;
    for (int i = from; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                a.ok = false;
                return {};
            }
            return argv[++i];
        };
        if (arg == "--align") {
            a.align = static_cast<std::uint32_t>(std::strtoul(next().c_str(), nullptr, 10));
        } else if (arg == "--no-dedup") {
            a.dedup = false;
        } else if (arg == "--prefix") {
            a.prefix = next();
        } else if (arg == "--trace") {
            a.traceFile = next();
            if (a.traceFile.empty()) a.ok = false;
        } else if (arg == "--base") {
            a.bases.push_back(next());
        } else if (arg.size() > 2 && arg.substr(0, 2) == "--") {
            std::cerr << "unknown option " << arg << "\n";
            a.ok = false;
        } else {
            a.positional.emplace_back(arg);
        }
    }
    return a;
}

void printStats(const PakWriteStats& s) {
    std::cout << "entries=" << s.entryCount << " files=" << s.fileCount << " tombstones=" << s.tombstoneCount
              << " uniqueBlobs=" << s.uniqueBlobCount << " deduped=" << s.dedupedEntryCount
              << " original=" << s.originalBytes << "B stored=" << s.storedBytes << "B archive=" << s.archiveSize
              << "B indexXXH64=" << std::hex << s.indexChecksum << std::dec << "\n";
}

Result<std::shared_ptr<PakReader>> openPak(const std::string& path) {
    PakOpenOptions options;
    options.memoryMap = true;
    return PakReader::open(toPath(path), options);
}

int cmdPack(const Args& a) {
    if (a.positional.size() != 2) {
        return usage();
    }
    PakWriteOptions options;
    options.dataAlignment = a.align;
    options.deduplicate = a.dedup;
    PakWriter writer(options);
    if (Status st = writer.addDirectory(toPath(a.positional[0]), a.prefix); !st.ok()) {
        return fail(st);
    }
    auto stats = writer.writeToFile(toPath(a.positional[1]));
    if (!stats) {
        return fail(stats.status());
    }
    printStats(*stats);
    return 0;
}

int cmdPatch(const Args& a) {
    if (a.positional.size() != 2 || a.bases.empty()) {
        return usage();
    }
    std::vector<std::shared_ptr<const PakReader>> layers;
    for (const auto& base : a.bases) {
        auto reader = openPak(base);
        if (!reader) {
            return fail(reader.status());
        }
        layers.push_back(std::move(reader).value());
    }
    PakWriteOptions options;
    options.dataAlignment = a.align;
    options.deduplicate = a.dedup;
    PakWriter writer(options);
    if (Status st = writer.addDirectory(toPath(a.positional[0]), a.prefix); !st.ok()) {
        return fail(st);
    }
    auto summary = writer.makePatchAgainst(layers);
    if (!summary) {
        return fail(summary.status());
    }
    auto stats = writer.writeToFile(toPath(a.positional[1]));
    if (!stats) {
        return fail(stats.status());
    }
    std::cout << "added=" << summary->added.size() << " modified=" << summary->modified.size()
              << " removed=" << summary->removed.size() << " unchanged=" << summary->unchanged << "\n";
    printStats(*stats);
    return 0;
}

int cmdUnpack(const Args& a) {
    if (a.positional.size() != 2) {
        return usage();
    }
    auto reader = openPak(a.positional[0]);
    if (!reader) {
        return fail(reader.status());
    }
    const auto outDir = toPath(a.positional[1]);
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    // Extraction goes through a writable LocalDirMount: every path is re-validated against traversal.
    auto out = LocalDirMount::create(outDir, LocalDirMount::Options{true, false});
    if (!out) {
        return fail(out.status());
    }
    std::size_t written = 0;
    for (std::size_t i = 0; i < (*reader)->entryCount(); ++i) {
        const auto& e = (*reader)->entry(i);
        if (e.isTombstone()) {
            continue;
        }
        auto data = (*reader)->readAll(i);
        if (!data) {
            return fail(data.status());
        }
        if (Status st = (*out)->write(e.path, *data); !st.ok()) {
            return fail(st);
        }
        ++written;
    }
    std::cout << "extracted " << written << " files\n";
    return 0;
}

int cmdList(const Args& a) {
    if (a.positional.size() != 1) {
        return usage();
    }
    auto reader = openPak(a.positional[0]);
    if (!reader) {
        return fail(reader.status());
    }
    for (const auto& e : (*reader)->entries()) {
        if (e.isTombstone()) {
            std::cout << "  [tombstone] " << e.path << "\n";
        } else {
            std::cout << "  " << e.originalSize << "\t@" << e.dataOffset << "\tcodec=" << e.compressorId << "\t"
                      << e.path << "\n";
        }
    }
    return 0;
}

int cmdVerify(const Args& a) {
    if (a.positional.size() != 1) {
        return usage();
    }
    auto reader = openPak(a.positional[0]);
    if (!reader) {
        return fail(reader.status());
    }
    if (Status st = (*reader)->verifyAll(); !st.ok()) {
        return fail(st);
    }
    std::cout << "OK: " << (*reader)->entryCount() << " entries verified (XXH64)\n";
    return 0;
}

int cmdDiff(const Args& a) {
    if (a.positional.size() != 2) {
        return usage();
    }
    auto from = openPak(a.positional[0]);
    auto to = openPak(a.positional[1]);
    if (!from) {
        return fail(from.status());
    }
    if (!to) {
        return fail(to.status());
    }
    const PakDiff d = diffPaks(**from, **to);
    for (const auto& p : d.added) {
        std::cout << "+ " << p << "\n";
    }
    for (const auto& p : d.removed) {
        std::cout << "- " << p << "\n";
    }
    for (const auto& p : d.modified) {
        std::cout << "~ " << p << "\n";
    }
    std::cout << "added=" << d.added.size() << " removed=" << d.removed.size() << " modified=" << d.modified.size()
              << " unchanged=" << d.unchanged << "\n";
    return 0;
}

int cmdInfo(const Args& a) {
    if (a.positional.size() != 1) {
        return usage();
    }
    auto reader = openPak(a.positional[0]);
    if (!reader) {
        return fail(reader.status());
    }
    const auto& h = (*reader)->header();
    std::cout << "entries=" << h.entryCount << " alignment=" << h.dataAlignment << " indexOffset=" << h.indexOffset
              << " indexSize=" << h.indexSize << " patch=" << ((*reader)->isPatch() ? "yes" : "no")
              << " indexXXH64=" << std::hex << h.indexChecksum << " baseXXH64=" << (*reader)->baseIndexChecksum()
              << std::dec << " mapped=" << ((*reader)->isMemoryMapped() ? "yes" : "no") << "\n";
    return 0;
}

int runCommand(std::string_view cmd, const Args& args);

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        return usage();
    }
    const std::string_view cmd = argv[1];
    const Args args = parseArgs(argc, argv, 2);
    if (!args.ok) {
        return usage();
    }
#if CYPAKYR_TRACE_ENABLED
    std::unique_ptr<cyi::Session> session;
    if (!args.traceFile.empty()) {
        session = std::make_unique<cyi::Session>();
        cyi::Config config;
        config.file = args.traceFile;
        std::string error;
        if (!session->Start(config, error)) {
            std::cerr << "warning: trace could not start: " << error << "\n";
        }
    }
#else
    if (!args.traceFile.empty()) {
        return fail(Status(ErrorCode::Unsupported, "--trace requires a CYPAKYR_TRACE=ON build"));
    }
#endif
    CYPAKYR_TRACE_THREAD("CyPakyr.CLI");
    const int result = runCommand(cmd, args);
#if CYPAKYR_TRACE_ENABLED
    if (session) session->Stop();
#endif
    return result;
}

namespace {
int runCommand(std::string_view cmd, const Args& args) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.CLI.Command");
    if (cmd == "pack") {
        return cmdPack(args);
    }
    if (cmd == "patch") {
        return cmdPatch(args);
    }
    if (cmd == "unpack") {
        return cmdUnpack(args);
    }
    if (cmd == "list") {
        return cmdList(args);
    }
    if (cmd == "verify") {
        return cmdVerify(args);
    }
    if (cmd == "diff") {
        return cmdDiff(args);
    }
    if (cmd == "info") {
        return cmdInfo(args);
    }
    return usage();
}

} // namespace
