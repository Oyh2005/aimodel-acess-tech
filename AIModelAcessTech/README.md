# AIModelAccessTech — 多模型 AI 大模型接入系统

一个用 **C++17** 从零实现的「多模型统一接入」智能聊天系统。它把 DeepSeek、ChatGPT、Gemini、通义千问等**云端大模型**，以及通过 Ollama 接入的**本地大模型**，封装在统一的 SDK 接口之下，并在其上提供一个支持**会话持久化**和**流式响应（SSE）**的 HTTP 聊天服务器与 Web 前端。

> 一句话概括架构：**前端页面 → HTTP 服务器（ChatServer）→ 聊天 SDK（ChatSDK）→ 各模型提供者（LLMProvider）→ 外部大模型 API**，会话与消息通过 SQLite 落盘。

---

## 目录

- [整体架构](#整体架构)
- [技术栈](#技术栈)
- [目录结构](#目录结构)
- [SDK 核心架构（重点）](#sdk-核心架构重点)
- [ChatServer 架构](#chatserver-架构)
- [核心数据结构](#核心数据结构)
- [一次请求的完整调用链](#一次请求的完整调用链)
- [HTTP 接口一览](#http-接口一览)
- [使用的设计模式](#使用的设计模式)
- [构建与运行](#构建与运行)

---

## 整体架构

整个系统分为三层、四个工程模块（`sdk` / `ChatServer` / `www 前端` / `test`），自上而下分层解耦：

```
┌───────────────────────────────────────────────────────────────────┐
│                      浏览器前端 (ChatServer/build/www)               │
│              index.html + script.js + styles.css                    │
│        会话列表 / 模型选择 / 消息收发 / 流式渲染（fetch + SSE）        │
└───────────────────────────────┬───────────────────────────────────┘
                                 │  HTTP / JSON / SSE
┌───────────────────────────────▼───────────────────────────────────┐
│                   ChatServer（可执行程序 AIChatServer）              │
│   main.cpp        : gflags 解析配置 / 环境变量取 APIKey / 启动        │
│   ChatServer.{h,cpp}: httplib::Server，注册路由，7 个请求处理函数     │
│   —— 只做「HTTP 协议适配」，业务全部委托给下层 SDK ——                 │
└───────────────────────────────┬───────────────────────────────────┘
                                 │  C++ 接口调用（链接静态库 ai_chat_sdk）
┌───────────────────────────────▼───────────────────────────────────┐
│                     ai_chat_sdk（静态库，核心）                      │
│                                                                     │
│   ┌──────────────────────── ChatSDK（门面 Facade）─────────────┐    │
│   │   对外唯一入口：initModels / createSession / sendMessage…   │    │
│   └──────────┬──────────────────────────────┬─────────────────┘    │
│              │                               │                      │
│      ┌───────▼────────┐              ┌───────▼─────────┐            │
│      │   LLMManager   │              │  SessionManager │            │
│      │  模型路由/管理  │              │   会话/消息管理   │           │
│      └───────┬────────┘              └───────┬─────────┘            │
│              │ 持有 map<name, Provider>       │ 持有内存缓存          │
│      ┌───────▼────────────────────┐  ┌───────▼─────────┐           │
│      │   LLMProvider（抽象基类）   │  │   DataManager    │           │
│      │  ├ DeepSeekProvider        │  │  SQLite 持久化   │           │
│      │  ├ ChatGPTProvider         │  │  sessions/messages│          │
│      │  ├ GeminiProvider          │  └─────────┬────────┘           │
│      │  ├ QianwenProvider         │            │                    │
│      │  └ OllamaLLMProvider       │      ┌─────▼──────┐             │
│      └───────┬────────────────────┘      │ chatDB.db  │             │
│              │ httplib HTTP(S) 客户端     └────────────┘             │
└──────────────┼──────────────────────────────────────────────────────┘
               │ HTTPS / JSON / SSE
┌──────────────▼──────────────────────────────────────────────────────┐
│   外部大模型：DeepSeek / OpenAI / Gemini / 通义千问 API  +  本地 Ollama │
└─────────────────────────────────────────────────────────────────────┘
```

**分层职责**：

| 层 | 模块 | 职责 |
|----|------|------|
| 表现层 | `www` 前端 | 纯静态页面，调用 HTTP 接口，渲染会话与流式消息 |
| 接入层 | `ChatServer` | HTTP 协议适配：解析请求 / 构造 JSON 响应 / SSE 推流，**不含业务逻辑** |
| 业务层 | `ChatSDK` | 门面，编排「会话管理」与「模型调用」两条线 |
| 能力层 | `LLMManager` + `LLMProvider` | 多模型注册、路由、统一调用；每个 Provider 屏蔽各厂商 API 差异 |
| 数据层 | `SessionManager` + `DataManager` | 会话/消息的内存缓存 + SQLite 落盘 |

---

## 技术栈

| 类别 | 选型 |
|------|------|
| 语言标准 | C++17 |
| HTTP 服务端 / 客户端 | [cpp-httplib](https://github.com/yhirose/cpp-httplib)（带 OpenSSL，支持 HTTPS） |
| JSON 序列化 | jsoncpp |
| 数据持久化 | SQLite3 |
| 日志 | spdlog + fmt（封装为 `INFO/WARN/ERR` 等宏） |
| 命令行/配置 | gflags（命令行参数 + `ChatServer.conf` 配置文件） |
| 构建系统 | CMake (>= 3.10) |
| 前端 | 原生 HTML / CSS / JavaScript（无框架） |

---

## 目录结构

```
AIModelAcessTech/
├── sdk/                          # 核心 SDK，编译为静态库 ai_chat_sdk
│   ├── include/
│   │   ├── ChatSDK.h             # 【门面】对外统一入口
│   │   ├── LLMManager.h          # 模型管理器（注册/路由/调用）
│   │   ├── LLMProvider.h         # 【抽象基类】所有模型提供者的统一接口
│   │   ├── DeepSeekProvider.h    # ┐
│   │   ├── ChatGPTProvider.h     # │ 各厂商云端模型实现
│   │   ├── GeminiProvider.h      # │（OpenAI 兼容 / Google 格式）
│   │   ├── QianwenProvider.h     # ┘
│   │   ├── OllamaLLMProvider.h   # 本地模型实现（Ollama，无需 APIKey）
│   │   ├── SessionManager.h      # 会话管理（内存缓存）
│   │   ├── DataManager.h         # SQLite 持久化
│   │   ├── common.h              # 公共数据结构（Message/Config/Session/ModelInfo）
│   │   └── util/myLog.h          # spdlog 日志封装
│   ├── src/                      # 上述头文件对应实现
│   └── CMakeLists.txt            # 生成静态库 + 安装头文件到 /usr/local
│
├── ChatServer/                   # HTTP 服务器，编译为可执行程序 AIChatServer
│   ├── ChatServer.{h,cpp}        # httplib 服务器 + 路由 + 请求处理
│   ├── main.cpp                  # 入口：gflags 配置解析、校验、启动
│   ├── build/www/                # 前端静态资源（运行时挂载到 "/"）
│   ├── required/                 # 需求说明文档（main 需求、前端需求）
│   └── CMakeLists.txt
│
├── test/                         # 测试工程
│   ├── testLLM.cpp               # SDK 集成测试
│   └── testSQLite/               # SQLite 用法验证
│
└── 板书/                         # 配套讲解资料
```

---

## SDK 核心架构（重点）

SDK 是整个项目的核心，采用**门面 + 策略 + 管理器**的分层设计。下面按「依赖关系」自上而下拆解每个类的角色与协作。

### 1. `ChatSDK` —— 门面（Facade）

[ChatSDK.h](sdk/include/ChatSDK.h) / [ChatSDK.cpp](sdk/src/ChatSDK.cpp) 是 SDK 对外的**唯一入口**，屏蔽了内部所有复杂度。它只持有两个成员，分别负责两条独立的线：

```cpp
class ChatSDK {
    LLMManager      _llmManager;       // 线①：和"模型"交互
    SessionManager  _sessionManager;   // 线②：和"会话"交互
    std::unordered_map<std::string, std::shared_ptr<Config>> _modelConfigs;
};
```

- **初始化**：`initModels(configs)` 内部分两步——
  1. `registerAllProvider()`：把 4 个云端 Provider + 若干 Ollama Provider **注册**进 `LLMManager`（通过 `dynamic_pointer_cast` 识别配置类型）；
  2. `initProviders()`：根据每份配置（`APIConfig` / `OllamaConfig`）**初始化**对应模型（注入 APIKey 或 endpoint）。
- **会话相关**（createSession / getSession / deleteSession / getSessionLists）：全部转发给 `_sessionManager`。
- **发消息**（`sendMessage` / `sendMessageStream`）：是**编排核心**，把"会话"和"模型"两条线串起来（见 [调用链](#一次请求的完整调用链)）。

### 2. `LLMManager` —— 模型管理器与路由

[LLMManager.h](sdk/include/LLMManager.h) 维护「模型名 → 提供者」的映射，负责**注册、初始化、按名路由调用**：

```cpp
class LLMManager {
    std::map<std::string, std::unique_ptr<LLMProvider>> _providers;   // 模型名 → 提供者
    std::map<std::string, ModelInfo>                    _modelInfos;  // 模型名 → 元信息/可用状态
};
```

- `registerProvider(name, provider)`：用 `std::move` 把 `unique_ptr<LLMProvider>` 存入 map（独占所有权）。
- `sendMessage(name, ...)` / `sendMessageStream(name, ...)`：先按 `name` 查表、校验可用性，再**多态调用**对应 Provider，自身**不关心**底层是哪家模型。

> 这是「**路由层**」：上层只给模型名，由它分发到正确的 Provider。

### 3. `LLMProvider` —— 抽象基类（策略接口）

[LLMProvider.h](sdk/include/LLMProvider.h) 定义了所有模型必须实现的**统一接口**，是「多模型统一接入」的关键抽象：

```cpp
class LLMProvider {
public:
    virtual bool        initModel(const std::map<std::string,std::string>& cfg) = 0;
    virtual bool        isAvailable() const = 0;
    virtual std::string getModelName() const = 0;
    virtual std::string getModelDesc() const = 0;
    virtual std::string sendMessage(const std::vector<Message>&, const ...&) = 0;          // 全量
    virtual std::string sendMessageStream(..., std::function<void(const std::string&,bool)> cb) = 0; // 流式
protected:
    bool _isAvailable; std::string _apiKey; std::string _endpoint;
};
```

具体实现（**策略模式**的各个策略）：

| 提供者 | 模型 | 接入方式 | 接口/格式特点 |
|--------|------|----------|---------------|
| `DeepSeekProvider` | deepseek-chat | 云端 API | `POST /v1/chat/completions`，OpenAI 兼容 |
| `ChatGPTProvider` | gpt-4o-mini | 云端 API | OpenAI 官方格式 |
| `GeminiProvider` | gemini-2.0-flash | 云端 API | Google 格式（请求/响应结构不同） |
| `QianwenProvider` | qwen-turbo | 云端 API | 阿里云兼容模式 |
| `OllamaLLMProvider` | 本地模型（如 deepseek-r1:1.5b） | 本地 Ollama | `POST /api/chat`，**无需 APIKey** |

每个 Provider 内部做同一件事：**组装该厂商要求的 JSON 请求 → 用 httplib 发 HTTP(S) → 解析响应**。流式响应统一通过 SSE（`data:` 分块、`[DONE]` 结束标记）解析，并用 `callback(增量内容, 是否结束)` 回调把增量数据交还上层。

> 新增一个模型 = 新写一个 `LLMProvider` 子类 + 在 `registerAllProvider` 注册，**上层代码零改动**——这就是该抽象带来的可扩展性。

### 4. `SessionManager` —— 会话管理（内存缓存层）

[SessionManager.h](sdk/include/SessionManager.h) 管理所有会话，是 SQLite 之上的**线程安全内存缓存**：

```cpp
class SessionManager {
    std::unordered_map<std::string, std::shared_ptr<Session>> _sessions;  // 内存缓存
    mutable std::mutex   _mutex;                                          // 保护并发
    std::atomic<int64_t> _sessionCounter;                                // 生成自增 id
    DataManager          _dataManager;                                    // 持有持久化层
};
```

- **读写穿透（write-through）**：`createSession` / `addMessage` 先更新内存、再落库；`getSession` 优先查内存，未命中回源数据库并回填缓存。
- **ID 生成**：会话 `session_<时间戳>_<8位计数>`，消息 `msg_<时间戳>_<计数>`。
- 启动时从 `DataManager.getAllSessions()` **加载历史会话**到内存。

### 5. `DataManager` —— 持久化（SQLite）

[DataManager.h](sdk/include/DataManager.h) 是对 SQLite3 的封装，全部操作用**预处理语句 + 互斥锁**保证安全。两张表：

```sql
sessions(session_id PK, model_name, create_time, update_time)
messages(message_id PK, session_id FK→sessions ON DELETE CASCADE, role, content, timestamp)
```

- 外键级联删除：删会话自动删其名下所有消息。
- `insertMessage` 在插消息的同时更新所属会话的 `update_time`（保证会话列表按最近活跃排序）。

### SDK 内部依赖关系小结

```
ChatSDK ──持有──> LLMManager ──持有 map──> LLMProvider(抽象)
   │                                          ├─ DeepSeekProvider ──httplib──> 云端 API
   │                                          ├─ ChatGPTProvider
   │                                          ├─ GeminiProvider
   │                                          ├─ QianwenProvider
   │                                          └─ OllamaLLMProvider ─httplib──> 本地 Ollama
   │
   └──持有──> SessionManager ──持有──> DataManager ──> SQLite(chatDB.db)

公共依赖：common.h（数据结构）、util/myLog（日志），被各层共享
```

---

## ChatServer 架构

[ChatServer.h](ChatServer/ChatServer.h) / [ChatServer.cpp](ChatServer/ChatServer.cpp) 是一层薄薄的「**HTTP 适配器**」，本身不含业务逻辑，只负责协议转换。

```cpp
class ChatServer {
    ServerConfig                          _config;       // 全部配置（host/port/各APIKey/ollama/温度…）
    std::unique_ptr<httplib::Server>      _chatServer;   // HTTP 服务器
    std::shared_ptr<ai_chat_sdk::ChatSDK> _chatSDK;      // 持有 SDK，业务全部委托给它
    std::atomic<bool>                     _isRunning;
};
```

- **构造时**：把 `ServerConfig` 拆成 5 份 `APIConfig`/`OllamaConfig`，调用 `_chatSDK->initModels(...)` 完成所有模型注册与初始化。
- **`start()`**：`setHttpRoutes()` 注册 7 条路由 → `set_mount_point("/", "./www")` 挂载前端静态资源 → 在**独立线程**中 `listen`（不阻塞主线程）。
- **请求处理函数**：每个 `handleXxxRequest` 做三件事——解析请求 JSON → 调用 `_chatSDK` 对应方法 → 用 jsoncpp 构造响应 JSON。流式接口 `handleSendMessageStreamRequest` 通过 httplib 的 `set_chunked_content_provider` + SDK 回调，把模型增量内容实时以 SSE（`data: ...\n\n` / `data: [DONE]`）推给浏览器。

[main.cpp](ChatServer/main.cpp) 负责启动流程：

```
gflags 解析（命令行 / ChatServer.conf 配置文件）
   → 从环境变量读取各 APIKey（deepseek_apikey / chatgpt_apikey / gemini_apikey_new / qianwen_apikey）
   → validateConfig 校验（温度 0~2、maxTokens>0、至少一个 APIKey、Ollama 三项要么都填要么都空）
   → 初始化日志 → 构造 ChatServer → start() → 主线程挂起等待
```

---

## 核心数据结构

全部定义在 [common.h](sdk/include/common.h)，是各层之间传递的「通用语言」：

```cpp
struct Message { messageId; role("user"/"assistant"); content; timestamp; };

struct Config  { modelName; temperature=0.7; maxTokens=2048;  virtual ~Config(); };  // 基类（虚析构以支持安全向下转型）
  struct APIConfig    : Config { apiKey; };                                          // 云端模型
  struct OllamaConfig : Config { modelName; modelDesc; endpoint; };                  // 本地模型

struct ModelInfo { modelName; modelDesc; provider; endpoint; isAvailable; };          // 模型元信息

struct Session   { sessionId; modelName; vector<Message> messages; createdAt; updatedAt; };
```

> `Config` 设虚析构，是为了在 `ChatSDK` 里用 `dynamic_pointer_cast<APIConfig/OllamaConfig>` **安全地向下转型**，从而区分"云端配置"与"本地配置"两条初始化路径。

---

## 一次请求的完整调用链

以「用户发一条消息、流式返回」为例，展示各层如何协作：

```
浏览器 script.js
  │  POST /api/message/async  { session_id, message }
  ▼
ChatServer::handleSendMessageStreamRequest
  │  解析 JSON，开启 chunked SSE 响应
  ▼
ChatSDK::sendMessageStream(sessionId, message, writeChunk)
  │  ① SessionManager.getSession(sessionId)          —— 取会话
  │  ② SessionManager.addMessage(user 消息)          —— 存用户消息(内存+DB)
  │  ③ SessionManager.getHistroyMessages()           —— 取上下文历史
  │  ④ 从 _modelConfigs 取 temperature/max_tokens     —— 组请求参数
  ▼
LLMManager::sendMessageStream(modelName, history, param, callback)
  │  按 modelName 查表 → 校验可用 → 多态分发
  ▼
DeepSeekProvider::sendMessageStream(...)              （或其他 Provider）
  │  组装 JSON → httplib POST(stream=true) → 解析 SSE 分块
  │  每个增量 chunk ──callback──> 一路回调到 ChatServer 的 writeChunk
  ▼  ……增量内容实时 SSE 推给浏览器，边生成边显示……
  │
  └─ 收到 [DONE] 后，完整回复返回给 ChatSDK
        ⑤ SessionManager.addMessage(assistant 消息)   —— 存模型回复
        ⑥ SessionManager.updateSessionTimestamp()      —— 更新会话活跃时间
```

`sendMessage`（非流式）流程一致，只是第④步之后直接拿到完整字符串、不走回调。

---

## HTTP 接口一览

| 方法 | 路径 | 功能 | 对应处理函数 |
|------|------|------|--------------|
| POST | `/api/session` | 创建新会话 | `handleCreateSessionRequest` |
| GET | `/api/sessions` | 获取所有会话列表 | `handleGetSessionListsRequest` |
| GET | `/api/models` | 获取可用模型列表 | `handleGetModelListsRequest` |
| DELETE | `/api/session/{id}` | 删除指定会话 | `handleDeleteSessionRequest` |
| GET | `/api/session/{id}/history` | 获取会话历史消息 | `handleGetHistoryMessagesRequest` |
| POST | `/api/message` | 发送消息（全量返回） | `handleSendMessageRequest` |
| POST | `/api/message/async` | 发送消息（流式 SSE） | `handleSendMessageStreamRequest` |

统一响应格式：`{ "success": bool, "message": string, "data": ... }`。

---

## 使用的设计模式

| 模式 | 应用位置 | 解决的问题 |
|------|----------|------------|
| **门面 Facade** | `ChatSDK` | 给上层一个简单入口，隐藏模型/会话/持久化的内部协作 |
| **策略 Strategy** | `LLMProvider` 抽象 + 各子类 | 用统一接口屏蔽不同厂商 API 差异，可运行时切换模型 |
| **工厂/注册** | `ChatSDK::registerAllProvider` | 集中创建并注册所有 Provider，新增模型只改这一处 |
| **管理器 Manager** | `LLMManager` / `SessionManager` / `DataManager` | 各自封装一类资源的生命周期与并发控制 |
| **写穿透缓存** | `SessionManager` + `DataManager` | 内存读写为主、SQLite 兜底持久化，兼顾性能与可靠 |
| **回调/观察者** | `sendMessageStream` 的 `callback` | 把"如何处理增量数据"的决定权交给调用方，实现端到端流式 |

---

## 构建与运行

> 项目在 Linux 下开发（依赖 `/usr/local/lib` 下的第三方库），构建依赖：`cmake`、`openssl`、`jsoncpp`、`sqlite3`、`spdlog`、`fmt`、`gflags`、`cpp-httplib`。

**1. 编译并安装 SDK 静态库**

```bash
cd sdk
cmake -S . -B build && cmake --build build
sudo cmake --install build      # 安装头文件到 /usr/local/include/ai_chat_sdk，库到 /usr/local/lib
```

**2. 编译 ChatServer**

```bash
cd ../ChatServer
cmake -S . -B build && cmake --build build   # 产物：build/AIChatServer
```

**3. 配置 APIKey（环境变量）并启动**

```bash
export deepseek_apikey=你的key
export chatgpt_apikey=你的key
export gemini_apikey_new=你的key
export qianwen_apikey=你的key

cd build
./AIChatServer --port=8080                                   # 仅云端模型
# 接入本地 Ollama 模型：
./AIChatServer --ollama_model_name=deepseek-r1:1.5b \
               --ollama_model_desc="本地推理模型" \
               --ollama_endpoint=http://localhost:11434
```

启动后浏览器访问 `http://<服务器IP>:8080/` 即可使用聊天页面。

**常用参数**（命令行或 `ChatServer.conf` 配置文件均可）：`--host` `--port` `--log_level` `--temperature` `--max_tokens` `--config_file`；`./AIChatServer -h` 查看接口说明与示例。
