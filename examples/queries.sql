-- Equivalent reference SQL (DuckDB); StrataDB invokes fixed physical plans.
CREATE TABLE transactions AS SELECT * FROM read_csv_auto('examples/transactions.csv');
CREATE TABLE customers AS SELECT * FROM read_csv_auto('examples/customers.csv');

SELECT COALESCE(SUM(amount), 0) AS total_amount, COUNT(*) AS transactions
FROM transactions WHERE amount > 100;

SELECT c.region, SUM(t.amount) AS total_amount, COUNT(*) AS transactions
FROM transactions t
JOIN customers c ON t.customer_id = c.customer_id
WHERE t.amount > 100
GROUP BY c.region ORDER BY c.region;
