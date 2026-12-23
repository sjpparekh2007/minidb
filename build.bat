@echo off
echo Building MiniDB (C++11)...
g++ -std=c++11 -O2 -Wall -Wextra -Iinclude src/bplus_tree.cpp src/storage.cpp src/sql_parser.cpp src/engine.cpp src/report_gen.cpp src/server.cpp src/main.cpp -o minidb.exe -lws2_32
if %ERRORLEVEL% NEQ 0 (
    echo Build FAILED.
    exit /b 1
)
echo Build succeeded: minidb.exe
echo Run: minidb.exe --seed --serve
