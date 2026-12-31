// Native Rime + Wanxiang + Octagram LTS benchmark runner (Microsoft Double Pinyin).
#include <rime_api.h>
#include <dlfcn.h>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
double now_ms() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

std::vector<std::string> split_tab(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream ss(line);
    for (std::string f; std::getline(ss, f, '\t');) out.push_back(f);
    return out;
}

std::vector<std::string> query_rime(RimeApi* api, RimeSessionId sid, const std::string& keys, int top = 9) {
    api->clear_composition(sid);
    for (unsigned char c : keys) {
        api->process_key(sid, static_cast<int>(c), 0);
    }
    std::vector<std::string> cands;
    RimeCandidateListIterator it{};
    if (api->candidate_list_begin(sid, &it)) {
        while (int(cands.size()) < top && api->candidate_list_next(&it)) {
            if (it.candidate.text) cands.emplace_back(it.candidate.text);
        }
        api->candidate_list_end(&it);
    }
    api->clear_composition(sid);
    return cands;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: rime_bench SHARED_DIR USER_DIR PLUGIN_SO [--deploy] [IN.tsv OUT.tsv ...]\n";
        return 2;
    }
    std::string shared_dir = argv[1];
    std::string user_dir = argv[2];
    std::string plugin_so = argv[3];

    void* handle = dlopen(plugin_so.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        std::cerr << "dlopen octagram failed: " << dlerror() << "\n";
        return 1;
    }

    RimeApi* api = rime_get_api();
    if (!api) {
        std::cerr << "rime_get_api returned null\n";
        return 1;
    }

    static const char* kModules[] = {"default", "octagram", "grammar", nullptr};
    RIME_STRUCT(RimeTraits, traits);
    traits.shared_data_dir = shared_dir.c_str();
    traits.user_data_dir = user_dir.c_str();
    traits.distribution_name = "Rime";
    traits.distribution_code_name = "hl-rime-bench";
    traits.distribution_version = "1.16.1";
    traits.app_name = "rime.hlbench";
    traits.modules = kModules;
    traits.min_log_level = 2;
    traits.log_dir = "";

    int argi = 4;
    bool do_deploy = false;
    if (argi < argc && std::string(argv[argi]) == "--deploy") {
        do_deploy = true;
        ++argi;
    }

    api->setup(&traits);
    if (do_deploy) {
        std::cerr << "[Rime] Deploying schema + prism in " << user_dir << " ...\n";
        double t0 = now_ms();
        api->initialize(&traits);
        if (api->start_maintenance(True)) {
            api->join_maintenance_thread();
        }
        api->finalize();
        std::cerr << "[Rime] Deployed in " << std::fixed << std::setprecision(1) << (now_ms() - t0) << " ms\n";
    }

    api->initialize(&traits);
    if (!api->find_module("octagram") && !api->find_module("grammar")) {
        std::cerr << "WARNING: octagram/grammar module not registered!\n";
    } else {
        std::cerr << "[Rime] Octagram grammar module verified active.\n";
    }

    RimeSessionId sid = api->create_session();
    if (!sid) {
        std::cerr << "create_session failed\n";
        api->finalize();
        return 1;
    }
    if (!api->select_schema(sid, "wanxiang_pure")) {
        std::cerr << "select_schema(wanxiang_pure) failed\n";
        api->destroy_session(sid);
        api->finalize();
        return 1;
    }
    api->set_option(sid, "ascii_mode", False);
    api->set_option(sid, "s2t", False);
    api->set_option(sid, "emoji", False);

    // Sanity check Microsoft Double Pinyin
    for (const char* k : {"nihk", "vsgo", "bzj;", "wzrrudpn"}) {
        auto res = query_rime(api, sid, k, 5);
        std::cerr << "  MSPY check " << k << " ->";
        for (auto& s : res) std::cerr << " [" << s << "]";
        std::cerr << "\n";
    }
    auto c1 = query_rime(api, sid, "nihk", 1);
    auto c2 = query_rime(api, sid, "vsgo", 1);
    if (c1.empty() || c1[0] != "你好" || c2.empty() || c2[0] != "中国") {
        std::cerr << "ERROR: Rime MSPY sanity check failed!\n";
        api->destroy_session(sid);
        api->finalize();
        return 1;
    }

    for (; argi + 1 < argc; argi += 2) {
        std::string in_path = argv[argi];
        std::string out_path = argv[argi + 1];
        std::ifstream fin(in_path);
        std::ofstream fout(out_path);
        if (!fin || !fout) {
            std::cerr << "Failed opening " << in_path << " or " << out_path << "\n";
            return 1;
        }
        std::string line;
        int n = 0, hits = 0;
        while (std::getline(fin, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            auto parts = split_tab(line);
            if (parts.size() < 2) continue;
            double t0 = now_ms();
            auto cands = query_rime(api, sid, parts[0], 9);
            double dt = now_ms() - t0;
            fout << parts[0] << '\t' << parts[1] << '\t' << std::fixed << std::setprecision(6) << dt;
            for (auto& c : cands) fout << '\t' << c;
            fout << '\n';
            ++n;
            if (!cands.empty() && cands[0] == parts[1]) ++hits;
        }
        std::cerr << "[Rime] " << in_path << " N=" << n << " Top1=" << std::fixed << std::setprecision(3)
                  << (100.0 * hits / std::max(1, n)) << "%\n";
    }

    api->destroy_session(sid);
    api->finalize();
    return 0;
}
