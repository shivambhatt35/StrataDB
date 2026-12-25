FROM python:3.12-slim
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt
COPY . .
RUN make all test
CMD ["python", "benchmarks/run.py", "--rows", "100000", "1000000", "--repeats", "5", "--output", "/tmp/results.json"]
