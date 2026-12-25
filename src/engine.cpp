#include "stratadb/engine.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <limits>
#include <unordered_set>

namespace strata {
Table::Table(std::vector<std::string> schema): names(std::move(schema)), columns(names.size()) {
    if(names.empty()) throw std::invalid_argument("empty schema");
    std::unordered_set<std::string> unique(names.begin(),names.end());
    if(unique.size()!=names.size()) throw std::invalid_argument("duplicate column name");
}
std::size_t Table::rows() const noexcept { return columns.front().size(); }
std::size_t Table::column(const std::string& name) const {
    auto it=std::find(names.begin(),names.end(),name);
    if(it==names.end()) throw std::invalid_argument("unknown column: "+name);
    return static_cast<std::size_t>(it-names.begin());
}
void Table::append(const std::vector<Value>& v) {
    if(v.size()!=columns.size()) throw std::invalid_argument("row width mismatch");
    for(std::size_t i=0;i<v.size();++i) columns[i].push_back(v[i]);
}
void Table::reserve(std::size_t n) { for(auto& c:columns)c.reserve(n); }
void Table::validate() const {
    if(columns.size()!=names.size()) throw std::logic_error("schema mismatch");
    for(auto& c:columns) if(c.size()!=rows()) throw std::logic_error("ragged columns");
}
Scan::Scan(const Table& t,std::size_t n): table_(t),batch_size_(n) {
    if(!n)throw std::invalid_argument("batch size must be nonzero");
    t.validate();
}
std::optional<Batch> Scan::next() {
    if(cursor_>=table_.rows()) return {};
    auto end=cursor_+std::min(batch_size_,table_.rows()-cursor_);
    Batch b{&table_,cursor_,end,false,{}}; cursor_=end; return b;
}
bool Predicate::matches(Value v) const noexcept {
    switch(comparison){case Compare::Greater:return v>constant;case Compare::GreaterEqual:return v>=constant;case Compare::Equal:return v==constant;case Compare::Less:return v<constant;}
    return false;
}
Batch filter(const Batch& b, Predicate p) {
    const auto& col=b.table->columns.at(p.column);
    Batch out{b.table,b.begin,b.end,true,{}};
    out.selection.reserve(b.filtered?b.selection.size():b.end-b.begin);
    b.for_each([&](std::size_t i){if(p.matches(col[i]))out.selection.push_back(i);});
    return out;
}
Value Projection::at(std::size_t c,std::size_t row) const { return table->columns.at(columns.at(c)).at(row); }
Projection project(const Table& t,const std::vector<std::string>& names) {
    Projection p{&t,{}}; for(auto& n:names)p.columns.push_back(t.column(n)); return p;
}
void Aggregate::add(Value v) {
    if((v>0 && sum>std::numeric_limits<Value>::max()-v)||(v<0 && sum<std::numeric_limits<Value>::min()-v)||count==std::numeric_limits<Value>::max())throw std::overflow_error("aggregate overflow");
    sum+=v; ++count;
}
HashIndex build_index(const Table& dim,std::size_t key,std::size_t payload) {
    dim.validate(); const auto& k=dim.columns.at(key);const auto& p=dim.columns.at(payload);
    HashIndex idx;idx.reserve(dim.rows());
    for(std::size_t i=0;i<dim.rows();++i)idx[k[i]].push_back(p[i]);
    return idx;
}
Aggregate scan_sum(const Table& f,Value threshold,std::size_t batch_size) {
    auto amount=f.column("amount"); Aggregate out; Scan scan(f,batch_size);
    while(auto b=scan.next()) {
        // Fused batch scan + predicate + aggregate avoids intermediate materialization.
        const Value* values=f.columns[amount].data();
        for(auto i=b->begin;i<b->end;++i)if(values[i]>threshold)out.add(values[i]);
    }
    return out;
}
Groups join_group(const Table& f,const Table& d,Value threshold,std::size_t batch_size) {
    auto idx=build_index(d,d.column("customer_id"),d.column("region"));
    auto key=f.column("customer_id"), amount=f.column("amount");
    const auto& keys=f.columns[key];const auto& amounts=f.columns[amount];
    std::unordered_map<Value,Aggregate> groups;
    Scan scan(f,batch_size);
    while(auto b=scan.next()){
        auto selected=filter(*b,{amount,Compare::Greater,threshold});
        selected.for_each([&](std::size_t i){
            auto it=idx.find(keys[i]); if(it!=idx.end()) for(auto region:it->second)groups[region].add(amounts[i]);
        });
    }
    return Groups(groups.begin(),groups.end());
}
Groups nested_loop_group(const Table& f,const Table& d,Value threshold) {
    f.validate();d.validate();Groups groups;
    auto& fk=f.columns[f.column("customer_id")];auto& am=f.columns[f.column("amount")];
    auto& dk=d.columns[d.column("customer_id")];auto& rg=d.columns[d.column("region")];
    for(std::size_t i=0;i<f.rows();++i) if(am[i]>threshold)
        for(std::size_t j=0;j<d.rows();++j)if(fk[i]==dk[j])groups[rg[j]].add(am[i]);
    return groups;
}
Aggregate row_scan_sum(const std::vector<Row>& rows,Value threshold){Aggregate a;for(auto& r:rows)if(r.amount>threshold)a.add(r.amount);return a;}
Table make_transactions(std::size_t n,std::size_t customers){
    if(!customers)throw std::invalid_argument("customers must be nonzero");
    if(n>1000000000 || customers>1000000000)throw std::invalid_argument("generator limit exceeded");
    Table t({"customer_id","amount","day"});t.reserve(n);
    for(std::size_t i=0;i<n;++i){
        auto x=static_cast<std::uint64_t>(i);
        t.columns[0].push_back((x*48271ULL+17)%customers);
        t.columns[1].push_back((x*7919ULL+23)%10000);
        t.columns[2].push_back(x%365);
    }return t;
}
Table make_customers(std::size_t n){
    Table t({"customer_id","region"});t.reserve(n);
    for(std::size_t i=0;i<n;++i){t.columns[0].push_back(static_cast<Value>(i));t.columns[1].push_back(static_cast<Value>(i%32));}return t;
}
std::vector<Row> to_rows(const Table& t){
    auto k=t.column("customer_id"),a=t.column("amount"),d=t.column("day");std::vector<Row> rows;rows.reserve(t.rows());
    for(std::size_t i=0;i<t.rows();++i) rows.push_back({t.columns[k][i],t.columns[a][i],t.columns[d][i]});
    return rows;
}
static std::vector<std::string> split(const std::string& line){
    std::vector<std::string> out;std::stringstream ss(line);std::string x;
    while(std::getline(ss,x,',')){if(!x.empty()&&x.back()=='\r')x.pop_back();out.push_back(x);}
    if(!line.empty()&&line.back()==',')out.push_back("");
    return out;
}
Table load_numeric_csv(const std::string& path){
    std::ifstream in(path);std::string line;if(!std::getline(in,line))throw std::runtime_error("cannot read CSV: "+path);
    Table t(split(line));std::size_t row=1;
    while(std::getline(in,line)){++row;if(line.empty())continue;auto parts=split(line);std::vector<Value> v;
        for(auto& x:parts){std::size_t taken=0;try{auto n=std::stoll(x,&taken);if(taken!=x.size())throw std::invalid_argument("suffix");v.push_back(n);}catch(...){throw std::runtime_error("invalid integer on CSV line "+std::to_string(row));}}
        t.append(v);
    }return t;
}
}
