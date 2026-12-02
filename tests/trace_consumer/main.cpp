// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include <cypakyr/CyPakyr.h>
#include <CyInsightLib/Trace.hpp>
#include <set>
#include <string>

struct Capture : cyi::TraceVisitor {
    std::set<std::string> sites;
    void Site(const cyi::SiteInfo& site) override { sites.insert(site.name); }
};

int main() {
    cyi::Session session;
    cyi::Config config;
    config.file = "consumer.cytrace";
    config.background_thread = false;
    std::string error;
    if (!session.Start(config, error)) return 1;
    {
        CYI_SCOPE("Application.Host");
        auto memory = std::make_shared<cypakyr::MemoryMount>();
        if (!memory->addFile("hello", "world")) return 2;
        cypakyr::Vfs vfs;
        if (!vfs.mount("/", memory, cypakyr::MountPriorities::Base)) return 3;
        auto result = vfs.readAll("/hello");
        if (!result || result->size() != 5) return 4;
    }
    session.Stop();
    Capture capture;
    cyi::TraceSummary summary;
    if (!cyi::ReadTrace(config.file, capture, summary, error, false)) return 5;
    if (!summary.complete || summary.dropped != 0) return 6;
    return capture.sites.contains("Application.Host") && capture.sites.contains("CyPakyr.Vfs.readAll") ? 0 : 7;
}
