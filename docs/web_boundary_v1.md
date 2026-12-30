# Web 客户端边界初步合同 V1

浏览器版本是特殊 Transport/Host Adapter，不是把原生 UDP、TUN、IOCP 搬到浏览器。WASM 可复用 Packet 操作、状态机、Codec、部分 Session/控制协议；原生 PAL Socket 和系统网络配置不复用。

浏览器普通网页不能任意打开 UDP/TCP。WebRTC DataChannel、WebTransport、WebSocket 的可靠性、顺序和中继语义不同，必须声明并与对端/网关协商。WebRTC 可能使用浏览器自己的 ICE/TURN，不等同于本项目原生 UDP 打洞和 Relay。

为避免未来改动 Core，Transport 从现在起不假定必有 `pal_socket`，采用可选 native handle + send/receive/close/capabilities 的上下文。Web 通过宿主事件驱动有限步 `progress`，不阻塞核心；原生客户端继续使用 `poll`/readiness 或 completion。浏览器适配器和 JS/WASM 胶水是独立构建目标，Tiny 原生版本不链接它们。

这已经冻结为架构边界，不冻结具体浏览器 API、服务端网关协议或 WebRTC 互通实现。若要与现有原生 UDP 客户端直接互通，浏览器端必须有兼容的 WebRTC/数据报端点或受控网关，不能仅因为复用了 C 代码就声称可以直接打洞。
