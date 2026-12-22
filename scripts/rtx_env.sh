# 在仓库根目录用 source 加载。
export CUDAToolkit_ROOT="$PWD/build/nvidia/sdk/usr/local/cuda-12.9"
export TRT_ROOT="$PWD/build/nvidia/sdk/usr"
export LD_LIBRARY_PATH="$TRT_ROOT/lib/x86_64-linux-gnu:$CUDAToolkit_ROOT/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export CMAKE_PREFIX_PATH="$PWD/build/sdk/onnxruntime-linux-x64-1.20.1:$TRT_ROOT${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
