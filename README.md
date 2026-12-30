# P2P Core 0.1

[架构基线 v1.3](docs/ARCHITECTURE.md) 第 3 节定义模块职责。空目录仅为预留位置。当前提供元数据和内部 POSIX 同步非阻塞 UDP PAL，不提供完整 SDK、Engine 或服务端。

在项目根目录使用 GNU Make 和支持 C99 的 GCC 或 Clang：

- `make`：编译 Packet 布局断言并将启用的模块归档到 `work/build/libp2p-core.a`。
- `make check` 或 `make test`：检查布局并按模块运行元数据和 UDP 回环测试，UDP 结果见 `work/results/phase12/udp.txt`。切换编译器或参数前先 `make clean`。
- `make verify`：另需 Clang（可指定 `CLANG=/path/to/clang`），运行原脚本并将 `work/results/layout.txt` 与历史样本 `tests/results.txt` 比对。仅检查 11 个目标的前端布局，不验证链接、运行或互通。
- `make clean`：删除 `work/` 中的生成构建、验证和临时文件。
- 构建档位与模块开关见 [`docs/build_profiles.md`](docs/build_profiles.md)：`BUILD_PROFILE=tiny|standard|full`，可用 `ENABLE_<module>=0|1` 覆盖；禁用目录的源码不会进入编译或归档。

`work/tmp/` 用于编译器临时文件。`work/` 自动创建，不纳入版本管理。
