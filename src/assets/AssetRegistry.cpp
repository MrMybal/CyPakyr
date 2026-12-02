// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"
#include "cypakyr/assets/AssetRegistry.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <set>

namespace cypakyr {

AssetRecord AssetRecord::fromMeta(const AssetMeta& meta, VirtualPath path) {
    AssetRecord r;
    r.uuid = meta.uuid;
    r.path = std::move(path);
    r.type = meta.type;
    r.category = meta.category;
    r.dependencies = meta.dependencies;
    r.properties = meta.properties;
    return r;
}

Status AssetRegistry::insertLocked(AssetRecord record, bool replace) {
    if (record.uuid.isNil()) {
        return Status(ErrorCode::InvalidArgument, "nil asset uuid");
    }
    if (!isValidAssetIdentifier(record.type) || !isValidAssetIdentifier(record.category)) {
        return Status(ErrorCode::InvalidArgument, "invalid asset type or category");
    }
    if (record.path.isRoot()) {
        return Status(ErrorCode::InvalidPath, "asset path cannot be the root");
    }
    const auto existing = records_.find(record.uuid);
    if (existing != records_.end() && !replace) {
        return Status(ErrorCode::AlreadyExists, "uuid already registered: " + record.uuid.toString());
    }
    const auto byPath = byPath_.find(record.path);
    if (byPath != byPath_.end() && byPath->second != record.uuid) {
        return Status(ErrorCode::AlreadyExists, "path already bound to another uuid: " + record.path.str());
    }
    if (existing != records_.end()) {
        byPath_.erase(existing->second.path);
    }
    byPath_[record.path] = record.uuid;
    const AssetUuid id = record.uuid;
    records_.insert_or_assign(id, std::move(record));
    return Status::success();
}

Status AssetRegistry::add(AssetRecord record) {
    std::unique_lock lock(mutex_);
    return insertLocked(std::move(record), false);
}

Status AssetRegistry::addOrReplace(AssetRecord record) {
    std::unique_lock lock(mutex_);
    return insertLocked(std::move(record), true);
}

bool AssetRegistry::remove(const AssetUuid& uuid) {
    std::unique_lock lock(mutex_);
    const auto it = records_.find(uuid);
    if (it == records_.end()) {
        return false;
    }
    byPath_.erase(it->second.path);
    records_.erase(it);
    return true;
}

Status AssetRegistry::rename(const AssetUuid& uuid, const VirtualPath& newPath) {
    std::unique_lock lock(mutex_);
    const auto it = records_.find(uuid);
    if (it == records_.end()) {
        return Status(ErrorCode::NotFound, uuid.toString());
    }
    AssetRecord moved = it->second;
    moved.path = newPath;
    return insertLocked(std::move(moved), true);
}

void AssetRegistry::clear() {
    std::unique_lock lock(mutex_);
    records_.clear();
    byPath_.clear();
}

std::optional<AssetRecord> AssetRegistry::find(const AssetUuid& uuid) const {
    std::shared_lock lock(mutex_);
    const auto it = records_.find(uuid);
    if (it == records_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<AssetUuid> AssetRegistry::findByPath(const VirtualPath& path) const {
    std::shared_lock lock(mutex_);
    const auto it = byPath_.find(path);
    if (it == byPath_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::size_t AssetRegistry::size() const {
    std::shared_lock lock(mutex_);
    return records_.size();
}

std::vector<AssetUuid> AssetRegistry::uuids() const {
    std::shared_lock lock(mutex_);
    std::vector<AssetUuid> out;
    out.reserve(records_.size());
    for (const auto& [id, rec] : records_) {
        (void)rec;
        out.push_back(id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<AssetUuid> AssetRegistry::dependentsOf(const AssetUuid& uuid) const {
    std::shared_lock lock(mutex_);
    std::vector<AssetUuid> out;
    for (const auto& [id, rec] : records_) {
        if (std::find(rec.dependencies.begin(), rec.dependencies.end(), uuid) != rec.dependencies.end()) {
            out.push_back(id);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Result<std::vector<AssetUuid>> AssetRegistry::dependencyOrder(const AssetUuid& root) const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetRegistry.dependencyOrder");
    std::shared_lock lock(mutex_);
    if (records_.find(root) == records_.end()) {
        return Status(ErrorCode::NotFound, "unknown asset " + root.toString());
    }
    enum class Color : std::uint8_t { Gray, Black };
    std::unordered_map<AssetUuid, Color> color;
    std::vector<AssetUuid> order;
    struct Frame {
        AssetUuid id;
        std::size_t next;
    };
    std::vector<Frame> stack{{root, 0}};
    color[root] = Color::Gray;
    while (!stack.empty()) {
        Frame& top = stack.back();
        const AssetRecord& rec = records_.at(top.id);
        if (top.next < rec.dependencies.size()) {
            const AssetUuid dep = rec.dependencies[top.next++];
            if (records_.find(dep) == records_.end()) {
                return Status(ErrorCode::NotFound,
                              "dangling dependency " + dep.toString() + " of " + top.id.toString());
            }
            const auto c = color.find(dep);
            if (c == color.end()) {
                color[dep] = Color::Gray;
                stack.push_back({dep, 0});
            } else if (c->second == Color::Gray) {
                std::string cycle;
                bool inCycle = false;
                for (const auto& f : stack) {
                    inCycle = inCycle || f.id == dep;
                    if (inCycle) {
                        cycle += records_.at(f.id).path.str() + " -> ";
                    }
                }
                cycle += records_.at(dep).path.str();
                return Status(ErrorCode::DependencyCycle, "dependency cycle: " + cycle);
            }
        } else {
            color[top.id] = Color::Black;
            order.push_back(top.id);
            stack.pop_back();
        }
    }
    return order;
}

std::vector<std::vector<AssetUuid>> AssetRegistry::findCycles() const {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetRegistry.findCycles");
    std::shared_lock lock(mutex_);
    // Tarjan's strongly connected components; a component is cyclic if it has >1 node or a self-edge.
    std::vector<AssetUuid> nodes;
    for (const auto& [id, rec] : records_) {
        (void)rec;
        nodes.push_back(id);
    }
    std::sort(nodes.begin(), nodes.end());
    std::unordered_map<AssetUuid, int> index;
    std::unordered_map<AssetUuid, int> low;
    std::unordered_map<AssetUuid, bool> onStack;
    std::vector<AssetUuid> stack;
    std::vector<std::vector<AssetUuid>> cycles;
    int counter = 0;

    std::function<void(const AssetUuid&)> strongConnect = [&](const AssetUuid& v) {
        index[v] = low[v] = counter++;
        stack.push_back(v);
        onStack[v] = true;
        for (const auto& w : records_.at(v).dependencies) {
            if (records_.find(w) == records_.end()) {
                continue;
            }
            if (index.find(w) == index.end()) {
                strongConnect(w);
                low[v] = std::min(low[v], low[w]);
            } else if (onStack[w]) {
                low[v] = std::min(low[v], index[w]);
            }
        }
        if (low[v] == index[v]) {
            std::vector<AssetUuid> component;
            AssetUuid w;
            do {
                w = stack.back();
                stack.pop_back();
                onStack[w] = false;
                component.push_back(w);
            } while (w != v);
            const auto& deps = records_.at(v).dependencies;
            const bool selfLoop = std::find(deps.begin(), deps.end(), v) != deps.end();
            if (component.size() > 1 || selfLoop) {
                std::sort(component.begin(), component.end());
                cycles.push_back(std::move(component));
            }
        }
    };
    for (const auto& n : nodes) {
        if (index.find(n) == index.end()) {
            strongConnect(n);
        }
    }
    std::sort(cycles.begin(), cycles.end());
    return cycles;
}

MetaScanReport AssetRegistry::scanMeta(const Vfs& vfs, const VirtualPath& root, const IMetaCodec& codec,
                                       bool recursive) {
    CYPAKYR_TRACE_SCOPE("CyPakyr.AssetRegistry.scanMeta");
    MetaScanReport report;
    std::vector<VirtualPath> dirs{root};
    while (!dirs.empty()) {
        const VirtualPath dir = dirs.back();
        dirs.pop_back();
        auto entries = vfs.list(dir);
        if (!entries) {
            report.errors.emplace_back(dir, entries.status());
            continue;
        }
        for (const auto& e : *entries) {
            auto child = dir.join(e.name);
            if (!child) {
                continue;
            }
            if (e.isDirectory) {
                if (recursive) {
                    dirs.push_back(std::move(child).value());
                }
                continue;
            }
            constexpr std::string_view kExt = ".meta";
            if (e.name.size() <= kExt.size() || e.name.compare(e.name.size() - kExt.size(), kExt.size(), kExt) != 0) {
                continue;
            }
            auto bytes = vfs.readAll(*child);
            if (!bytes) {
                report.errors.emplace_back(*child, bytes.status());
                continue;
            }
            auto meta = codec.decode(*bytes);
            if (!meta) {
                report.errors.emplace_back(*child, meta.status());
                continue;
            }
            const std::string& metaPath = child->str();
            auto assetPath = VirtualPath::parse(std::string_view(metaPath).substr(0, metaPath.size() - kExt.size()));
            if (!assetPath || !vfs.exists(*assetPath)) {
                report.errors.emplace_back(*child, Status(ErrorCode::NotFound, "asset described by .meta is missing"));
                continue;
            }
            Status st = addOrReplace(AssetRecord::fromMeta(*meta, std::move(assetPath).value()));
            if (!st.ok()) {
                report.errors.emplace_back(*child, st);
                continue;
            }
            ++report.registered;
        }
    }
    return report;
}

} // namespace cypakyr
