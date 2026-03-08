# Elf3Doubao
```
sudo apt install libgflags-dev openssl libsndfile1-dev 
# 1. 配置阶段，指定安装到当前目录下的 awsome_release
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=./awsome_release

# 2. 编译
cmake --build build -j$(nproc)

# 3. 执行安装（部署）
cmake --install build
```