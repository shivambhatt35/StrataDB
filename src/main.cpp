#include "stratadb/engine.hpp"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <limits>
#include <string>
#include <cctype>
#ifdef __unix__
#include <sys/resource.h>
#endif
using namespace strata;
using Clock = std::chrono::steady_clock;

namespace {
struct Options {
    std::size_t rows = 1000000, customers = 10000, repeats = 5, batch = DEFAULT_BATCH;
    Value threshold = 5000;
    std::string query = "join", fact_csv, dim_csv;
    bool explain = false, help = false;
};
std::size_t parse_size(const std::string& value, const std::string& name) {
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument("invalid nonnegative integer for " + name);
    std::size_t consumed = 0;
    auto number = std::stoull(value, &consumed);
    if (consumed != value.size() || number > std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument("integer out of range for " + name);
    return static_cast<std::size_t>(number);
}
Value parse_threshold(const std::string& value) {
    std::size_t consumed = 0;
    auto number = std::stoll(value, &consumed);
    if (consumed != value.size()) throw std::invalid_argument("invalid threshold");
    return number;
}
Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--help") { o.help = true; continue; }
        if (a == "--explain") { o.explain = true; continue; }
        if (i+1 >= argc) throw std::invalid_argument("missing argument for " + a);
        std::string v = argv[++i];
        if (a == "--rows") o.rows = parse_size(v, a);
        else if (a == "--customers") o.customers = parse_size(v, a);
        else if (a == "--repeats") o.repeats = parse_size(v, a);
        else if (a == "--batch") o.batch = parse_size(v, a);
        else if (a == "--threshold") o.threshold = parse_threshold(v);
        else if (a == "--query") o.query = v;
        else if (a == "--fact-csv") o.fact_csv = v;
        else if (a == "--dim-csv") o.dim_csv = v;
        else throw std::invalid_argument("unknown option: " + a);
    }
    if (o.help) return o;
    if (!o.repeats || o.repeats > 100 || !o.batch || !o.customers)
        throw std::invalid_argument("customers and batch must be positive; repeats must be 1--100");
    if (o.query != "scan" && o.query != "row_scan" && o.query != "join" && o.query != "nested")
        throw std::invalid_argument("unknown query: " + o.query);
    return o;
}
void explain(const Options& o) {
    auto predicate = "amount > " + std::to_string(o.threshold);
    std::cout << "StrataDB physical plan (" << o.query << ")\n";
    if (o.query == "join") {
        std::cout << "HashAggregate[region; SUM(amount), COUNT(*)]\n"
                  << "  HashInnerJoin[customer_id; build=customers, probe=transactions]\n"
                  << "    BuildHashIndex[customer_id -> region(s)]\n"
                  << "      ColumnScan[customers]\n"
                  << "    SelectionFilter[" << predicate << "]\n"
                  << "      BatchScan[transactions; batch=" << o.batch << "]\n";
    } else if (o.query == "nested") {
        std::cout << "GroupAggregate[region; SUM(amount), COUNT(*)]\n"
                  << "  NestedLoopInnerJoin[customer_id]\n"
                  << "    Filter[" << predicate << "]\n"
                  << "      Scan[transactions]\n"
                  << "    Scan[customers]\n";
    } else {
        std::cout << "Aggregate[SUM(amount), COUNT(*)]\n"
                  << "  Filter[" << predicate << "]\n"
                  << (o.query == "row_scan" ? "    RowScan[transactions]\n" :
                      "    ColumnBatchScan[transactions.amount; batch=" + std::to_string(o.batch) + "]\n");
    }
}
void emit_groups(const Groups& g) {
    std::cout << "[";
    bool first = true;
    for (const auto& [k, v] : g) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "[" << k << "," << v.sum << "," << v.count << "]";
    }
    std::cout << "]";
}
long peak_kib() {
#ifdef __unix__
    rusage r{};
    if (getrusage(RUSAGE_SELF, &r) != 0) return -1;
#ifdef __APPLE__
    return r.ru_maxrss / 1024;
#else
    return r.ru_maxrss;
#endif
#else
    return -1;
#endif
}
}  // namespace

int main(int argc, char** argv) try {
    const Options o = parse(argc, argv);
    if (o.help) {
        std::cout << "stratadb --rows N --customers N --query scan|row_scan|join|nested\n"
                  << "         --repeats N --batch N --threshold N [--fact-csv PATH --dim-csv PATH]\n"
                  << "         [--explain] [--help]\n"
                  << "--explain prints the physical plan without loading or executing data.\n";
        return 0;
    }
    if (o.explain) { explain(o); return 0; }
    auto f = o.fact_csv.empty() ? make_transactions(o.rows, o.customers) : load_numeric_csv(o.fact_csv);
    auto d = o.dim_csv.empty() ? make_customers(o.customers) : load_numeric_csv(o.dim_csv);
    std::vector<Row> rows;
    if (o.query == "row_scan") rows = to_rows(f);
    if (o.query == "nested" && f.rows() && d.rows() > 100000000 / f.rows())
        throw std::invalid_argument("nested-loop capped at 100M candidate pairs");

    Groups result;
    Aggregate scalar;
    std::vector<double> ms;
    const auto run = [&]() {
        if (o.query == "join") result = join_group(f, d, o.threshold, o.batch);
        else if (o.query == "nested") result = nested_loop_group(f, d, o.threshold);
        else if (o.query == "scan") scalar = scan_sum(f, o.threshold, o.batch);
        else scalar = row_scan_sum(rows, o.threshold);
    };
    run();  // warm-up is excluded from timed repetitions
    for (std::size_t i = 0; i < o.repeats; ++i) {
        auto start = Clock::now();
        run();
        auto end = Clock::now();
        ms.push_back(std::chrono::duration<double, std::milli>(end - start).count());
    }
    std::cout << std::setprecision(9) << "{\"engine\":\"stratadb\",\"query\":\"" << o.query
              << "\",\"rows\":" << f.rows() << ",\"customers\":" << d.rows()
              << ",\"batch\":" << o.batch << ",\"threshold\":" << o.threshold
              << ",\"peak_rss_kib\":" << peak_kib() << ",\"times_ms\":[";
    for (std::size_t i = 0; i < ms.size(); ++i) {
        if (i) std::cout << ",";
        std::cout << ms[i];
    }
    std::cout << "],\"result\":";
    if (o.query == "join" || o.query == "nested") emit_groups(result);
    else std::cout << "[" << scalar.sum << "," << scalar.count << "]";
    std::cout << "}\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "StrataDB: " << e.what() << "\n";
    return 1;
}
