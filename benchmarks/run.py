#!/usr/bin/env python3
"""Reproducible single-thread query benchmark, with exact result validation."""
import argparse, csv, json, os, platform, resource, statistics, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
QUERIES = {
    "scan": "SELECT COALESCE(SUM(amount),0), COUNT(*) FROM transactions WHERE amount > ?",
    "join": """SELECT c.region, SUM(t.amount), COUNT(*) FROM transactions t
               INNER JOIN customers c ON t.customer_id=c.customer_id
               WHERE t.amount > ? GROUP BY c.region ORDER BY c.region""",
}
def peak_kib():
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    return int(peak / 1024 if sys.platform == "darwin" else peak)
def worker(args):
    import duckdb
    con=duckdb.connect(":memory:")
    con.execute("SET threads=1")
    con.execute(f"""CREATE TABLE transactions AS SELECT
        ((i*48271+17)%{args.customers})::BIGINT AS customer_id,
        ((i*7919+23)%10000)::BIGINT AS amount,
        (i%365)::BIGINT AS day FROM range({args.rows[0]}) t(i)""")
    con.execute(f"""CREATE TABLE customers AS SELECT i::BIGINT AS customer_id,
        (i%32)::BIGINT AS region FROM range({args.customers}) t(i)""")
    q=QUERIES[args.query]
    def execute():
        data=con.execute(q,[args.threshold]).fetchall()
        return list(data[0]) if args.query=="scan" else [list(x) for x in data]
    expected=execute()
    times=[]
    for _ in range(args.repeats):
        start=time.perf_counter_ns(); result=execute(); end=time.perf_counter_ns()
        if result!=expected: raise RuntimeError("DuckDB nondeterministic result")
        times.append((end-start)/1e6)
    print(json.dumps({"engine":"duckdb","query":args.query,"rows":args.rows[0],
      "customers":args.customers,"threshold":args.threshold,"batch":None,
      "peak_rss_kib":peak_kib(),"times_ms":times,"result":expected}))
def run_json(cmd):
    return json.loads(subprocess.check_output(cmd, text=True, cwd=ROOT))
def native(args,n,q,customers=None):
    return run_json([str(ROOT/"build/stratadb"),"--rows",str(n),"--customers",str(customers or args.customers),
       "--query",q,"--threshold",str(args.threshold),"--repeats",str(args.repeats),"--batch",str(args.batch)])
def reference(args,n,q):
    return run_json([sys.executable,str(Path(__file__).resolve()),"--worker","--rows",str(n),
       "--customers",str(args.customers),"--query",q,"--threshold",str(args.threshold),"--repeats",str(args.repeats)])
def summarize(item,experiment):
    med=statistics.median(item["times_ms"])
    return {"experiment":experiment,"engine":item["engine"],"query":item["query"],"rows":item["rows"],
      "customers":item["customers"],"median_ms":round(med,4),"min_ms":round(min(item["times_ms"]),4),
      "max_ms":round(max(item["times_ms"]),4),"rows_per_sec":round(item["rows"]/(med/1000)),
      "peak_rss_mib":round(item["peak_rss_kib"]/1024,2),"repeats":len(item["times_ms"])}
def main():
    p=argparse.ArgumentParser()
    p.add_argument("--rows",nargs="+",type=int,default=[100000,1000000,10000000])
    p.add_argument("--customers",type=int,default=10000)
    p.add_argument("--repeats",type=int,default=5)
    p.add_argument("--threshold",type=int,default=5000)
    p.add_argument("--batch",type=int,default=2048)
    p.add_argument("--query",choices=QUERIES,default="join")
    p.add_argument("--worker",action="store_true")
    p.add_argument("--output",type=Path,default=ROOT/"benchmarks/results.json")
    p.add_argument("--no-baselines",action="store_true")
    args=p.parse_args()
    if min(args.rows)<=0 or args.customers<=0 or not 1<=args.repeats<=100 or args.batch<=0: p.error("invalid sizes")
    if args.worker: return worker(args)
    import duckdb
    data=[]; summaries=[]
    def add(item,exp):
        data.append(item|{"experiment":exp}); summaries.append(summarize(item,exp))
        print(exp,item["engine"],item["query"],item["rows"],f'{summaries[-1]["median_ms"]:.3f} ms',flush=True)
    for n in args.rows:
        for q in ("scan","join"):
            a=native(args,n,q); b=reference(args,n,q)
            if a["result"]!=b["result"]: raise AssertionError(f"mismatch {n} {q}")
            add(a,"duckdb_comparison");add(b,"duckdb_comparison")
        if not args.no_baselines:
            row=native(args,n,"row_scan"); col=next(x for x in data if x["rows"]==n and x["engine"]=="stratadb" and x["query"]=="scan")
            if row["result"]!=col["result"]: raise AssertionError("row/column mismatch")
            add(row,"storage_baseline")
    if not args.no_baselines:
        for q in ("join","nested"):
            item=native(args,10000,q,1000); add(item,"join_algorithm")
        if data[-1]["result"]!=data[-2]["result"]:raise AssertionError("nested/hash mismatch")
    cpu="unknown"
    try:
        cpu=next(line.split(":",1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines() if line.startswith("model name"))
    except (OSError,StopIteration):pass
    env={"platform":platform.platform(),"cpu_model":cpu,"python":platform.python_version(),"duckdb":duckdb.__version__,
        "compiler":subprocess.check_output(["g++","--version"],text=True).splitlines()[0],"threads":1,
        "threshold":args.threshold,"batch":args.batch,"compiler_flags":"Makefile default -O3 -std=c++17 (unless overridden)",
        "method":"One warm-up + timed repetitions in separate processes; dataset construction excluded; includes hash build and result production.",
        "rss_definition":"Process peak RSS including dataset construction, runtime and engine; not query-only allocation."}
    args.output.parent.mkdir(parents=True,exist_ok=True)
    args.output.write_text(json.dumps({"environment":env,"all_results_equal":True,"summary":summaries,"raw":data},indent=2)+"\n")
    with args.output.with_suffix(".csv").open("w",newline="") as f:
        w=csv.DictWriter(f,fieldnames=list(summaries[0]));w.writeheader();w.writerows(summaries)
    print("Validated all exact results. Wrote",args.output,flush=True)
if __name__=="__main__": main()
