#!/bin/bash

# 1. 配置与生成构建系统（-B 会自动创建 build 目录）
cmake -B ./build -DCMAKE_BUILD_TYPE=Release

# 检查上一步是否执行成功，如果失败则退出脚本，不再继续执行
if [ $? -ne 0 ]; then
    echo "CMake 配置失败，已终止脚本！"
    exit 1
fi

# 2. 调用编译器进行实际编译（--parallel 开启多线程加速）
cmake --build ./build --parallel

if [ $? -ne 0 ]; then
    echo "编译失败，已终止脚本！"
    exit 1
fi

cd build
ctest --verbose
