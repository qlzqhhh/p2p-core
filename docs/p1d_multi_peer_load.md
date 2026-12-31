# 多 Peer 持续窗口补测

基准执行入口为 `make CC=gcc BUILD_PROFILE=standard bench-window`，结果不属于 `check`、`verify` 或 CI。此次在 Linux x86_64 i7-9700K 上通过 `taskset -c 7` 固定 CPU 7，以 GCC `-O2` 运行三轮。每组 500 ms，1/2/4/8 Peer、每 Peer 窗口 1/16、64/1200 B；单线程 requester 共享一个 socket，echo Peer 各有独立 socket。

基准对每个已核验响应记录请求到响应的 loopback RTT，报告最近秩 p50/p99。每 Peer 的收发计数和请求序号被逐项核验，峰值 outstanding 等于 peer_count × window；完成数相差至多 1，Jain 指数约 1.000000，未发生超时。TX `P2P_AGAIN` 为 0–4 次/组且对应显式预算 refill，RX `P2P_AGAIN` 为 0。

三轮观察范围：窗口 1 总吞吐约 247k–277k pairs/s；窗口 16 下 8 Peer、1200 B 为约 221k–243k pairs/s。窗口 16 没有提高总吞吐。窗口 1 的 RTT 随 Peer 数增加；窗口 16 的排队 RTT 更高，8 Peer、64 B p50 约 479–493 us、p99 约 559 us–1.03 ms，8 Peer、1200 B p50 约 521–563 us、p99 约 650–830 us。单线程闭环中的公平性不说明慢 Peer 或真实网络条件。

这是组合路径测量，同时含 Peer 查找、计划准入/补充、编码、UDP TX/RX、轮询和 Engine Event 处理；没有分别隔离这些部分的 CPU 时间，不能将速率或延迟变化归因于单一子系统，也不代表双机或公网。S4.4 双机验证仍未完成。三轮原始输出和确切计数位于工作目录阶段结果 `/root/tmp/stage4/p1d/window-round-1.log` 至 `window-round-3.log`。
