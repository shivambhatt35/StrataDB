#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <unordered_map>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

namespace strata {
using Value = std::int64_t;
constexpr std::size_t DEFAULT_BATCH = 2048;
struct Table {
    std::vector<std::string> names;
    std::vector<std::vector<Value>> columns;
    explicit Table(std::vector<std::string> schema);
    std::size_t rows() const noexcept;
    std::size_t column(const std::string& name) const;
    void append(const std::vector<Value>& values);
    void reserve(std::size_t n);
    void validate() const;
};
struct Batch {
    const Table* table;
    std::size_t begin, end;
    // Empty selection means zero rows when filtered is true.
    bool filtered = false;
    std::vector<std::size_t> selection;
    template<class F> void for_each(F&& f) const {
        if (filtered) for (auto i : selection) f(i);
        else for (auto i = begin; i < end; ++i) f(i);
    }
};
class Scan {
    const Table& table_;
    std::size_t batch_size_, cursor_=0;
public:
    Scan(const Table& table, std::size_t batch_size=DEFAULT_BATCH);
    std::optional<Batch> next();
};
enum class Compare { Greater, GreaterEqual, Equal, Less };
struct Predicate {
    std::size_t column;
    Compare comparison;
    Value constant;
    bool matches(Value value) const noexcept;
};
Batch filter(const Batch& batch, Predicate pred);
// A projection is a non-owning view: columns are not copied.
struct Projection {
    const Table* table;
    std::vector<std::size_t> columns;
    Value at(std::size_t column, std::size_t row) const;
};
Projection project(const Table& table, const std::vector<std::string>& names);
struct Aggregate {
    Value sum=0, count=0;
    void add(Value v);
    bool operator==(const Aggregate& other) const { return sum==other.sum && count==other.count; }
};
using Groups = std::map<Value, Aggregate>;
using HashIndex = std::unordered_map<Value, std::vector<Value>>;
HashIndex build_index(const Table& dim, std::size_t key, std::size_t payload);
Aggregate scan_sum(const Table& fact, Value threshold, std::size_t batch_size=DEFAULT_BATCH);
Groups join_group(const Table& fact, const Table& dim, Value threshold, std::size_t batch_size=DEFAULT_BATCH);
Groups nested_loop_group(const Table& fact, const Table& dim, Value threshold);
struct Row { Value customer_id, amount, day; };
Aggregate row_scan_sum(const std::vector<Row>& rows, Value threshold);
Table make_transactions(std::size_t n, std::size_t customers);
Table make_customers(std::size_t n);
std::vector<Row> to_rows(const Table& t);
Table load_numeric_csv(const std::string& path);
}
