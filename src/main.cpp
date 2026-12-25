#include "stratadb/engine.hpp"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <functional>
#include <string>
#include <cstdlib>
#ifdef __unix__
#include <sys/resource.h>
#endif
using namespace strata;
using Clock=std::chrono::steady_clock;
static void emit_groups(const Groups& g){
    std::cout<<"[";bool first=true;
    for(auto& [k,v]:g){if(!first)std::cout<<",";first=false;std::cout<<"["<<k<<","<<v.sum<<","<<v.count<<"]";}
    std::cout<<"]";
}
static long peak_kib(){
#ifdef __unix__
    rusage r{};getrusage(RUSAGE_SELF,&r);
#ifdef __APPLE__
    return r.ru_maxrss/1024;
#else
    return r.ru_maxrss;
#endif
#else
    return -1;
#endif
}
int main(int argc,char** argv) try {
    std::size_t n=1000000,customers=10000,repeats=5,batch=DEFAULT_BATCH;Value threshold=5000;
    std::string query="join",fact_csv,dim_csv;
    for(int i=1;i<argc;++i){
        std::string a=argv[i];if(a=="--help"){std::cout<<"stratadb --rows N --customers N --query scan|row_scan|join|nested --repeats N --batch N --threshold N [--fact-csv PATH --dim-csv PATH]\n";return 0;}
        if(i+1>=argc)throw std::invalid_argument("missing argument for "+a);
        std::string v=argv[++i];
        if(a=="--rows")n=std::stoull(v);else if(a=="--customers")customers=std::stoull(v);else if(a=="--query")query=v;else if(a=="--repeats")repeats=std::stoull(v);else if(a=="--batch")batch=std::stoull(v);else if(a=="--threshold")threshold=std::stoll(v);else if(a=="--fact-csv")fact_csv=v;else if(a=="--dim-csv")dim_csv=v;else throw std::invalid_argument("unknown option: "+a);
    }
    if(repeats==0||repeats>100||batch==0)throw std::invalid_argument("invalid repeats or batch size");
    if(query!="scan"&&query!="row_scan"&&query!="join"&&query!="nested")throw std::invalid_argument("unknown query");
    auto f=fact_csv.empty()?make_transactions(n,customers):load_numeric_csv(fact_csv);
    auto d=dim_csv.empty()?make_customers(customers):load_numeric_csv(dim_csv);
    std::vector<Row> rows;if(query=="row_scan")rows=to_rows(f);
    if(query=="nested"&&f.rows()&&d.rows()>100000000/f.rows())throw std::invalid_argument("nested-loop capped at 100M candidate pairs");
    Groups result;Aggregate scalar;std::vector<double> ms;
    auto run=[&](){
        if(query=="join")result=join_group(f,d,threshold,batch);
        else if(query=="nested")result=nested_loop_group(f,d,threshold);
        else if(query=="scan")scalar=scan_sum(f,threshold,batch);
        else scalar=row_scan_sum(rows,threshold);
    };
    run(); // warmup, excluded
    for(std::size_t i=0;i<repeats;++i){auto start=Clock::now();run();auto end=Clock::now();ms.push_back(std::chrono::duration<double,std::milli>(end-start).count());}
    std::cout<<std::setprecision(9)<<"{\"engine\":\"stratadb\",\"query\":\""<<query<<"\",\"rows\":"<<f.rows()<<",\"customers\":"<<d.rows()<<",\"batch\":"<<batch<<",\"threshold\":"<<threshold<<",\"peak_rss_kib\":"<<peak_kib()<<",\"times_ms\":[";
    for(std::size_t i=0;i<ms.size();++i){if(i)std::cout<<",";std::cout<<ms[i];}
    std::cout<<"],\"result\":";
    if(query=="join"||query=="nested")emit_groups(result);else std::cout<<"["<<scalar.sum<<","<<scalar.count<<"]";
    std::cout<<"}\n";return 0;
}catch(const std::exception& e){std::cerr<<"StrataDB: "<<e.what()<<"\n";return 1;}
