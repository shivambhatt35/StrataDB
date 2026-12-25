#include "stratadb/engine.hpp"
#include <iostream>
#include <stdexcept>
#include <limits>
#include <fstream>
#include <cstdio>
using namespace strata;
#define CHECK(...) do{if(!(__VA_ARGS__))throw std::runtime_error("check failed: " #__VA_ARGS__);}while(0)
int main(){
    Table f({"customer_id","amount","day"});
    f.append({1,100,0});f.append({1,300,1});f.append({2,500,2});f.append({9,700,3});
    Table d({"customer_id","region"});
    d.append({1,10});d.append({1,11});d.append({2,10});
    Scan scan(f,3); auto a=scan.next();CHECK(a&&a->end-a->begin==3);
    auto b=scan.next();CHECK(b&&b->end-b->begin==1);CHECK(!scan.next());
    auto selected=filter(*a,{1,Compare::Greater,100});CHECK(selected.selection==std::vector<std::size_t>({1,2}));
    auto empty=filter(selected,{1,Compare::Less,0});CHECK(empty.filtered&&empty.selection.empty());
    std::size_t count=0;empty.for_each([&](auto){++count;});CHECK(count==0);
    CHECK(project(f,{"amount","customer_id"}).at(0,2)==500);
    CHECK(scan_sum(f,100,1)==Aggregate{1500,3});
    CHECK(row_scan_sum(to_rows(f),100)==scan_sum(f,100));
    Groups expected{{10,{800,2}},{11,{300,1}}};
    CHECK(join_group(f,d,100,2)==expected);CHECK(nested_loop_group(f,d,100)==expected);
    CHECK(join_group(f,d,999,2).empty());CHECK(join_group(Table({"customer_id","amount","day"}),d,0).empty());
    CHECK(join_group(f,Table({"customer_id","region"}),0).empty());
    bool threw=false;try{Scan invalid(f,0);}catch(const std::invalid_argument&){threw=true;}CHECK(threw);
    threw=false;try{f.append({1});}catch(const std::invalid_argument&){threw=true;}CHECK(threw);
    threw=false;try{Aggregate v{std::numeric_limits<Value>::max(),0};v.add(1);}catch(const std::overflow_error&){threw=true;}CHECK(threw);
    auto ft=make_transactions(1003,17);auto dt=make_customers(17);
    for(auto threshold:{0,5000,9999})for(auto bs:{1,7,2048})CHECK(join_group(ft,dt,threshold,bs)==nested_loop_group(ft,dt,threshold));
    const char* tmp="stratadb_test.csv";{std::ofstream out(tmp);out<<"customer_id,amount,day\n1,50,0\n2,90,1\n";}
    auto csv=load_numeric_csv(tmp);std::remove(tmp);CHECK(csv.rows()==2);CHECK(scan_sum(csv,50)==Aggregate{90,1});
    std::cout<<"All engine tests passed (scan boundaries, selection, projection, duplicate/unmatched joins, overflow, CSV, differential).\n";
}
