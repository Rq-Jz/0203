// src/server.h — 本地 HTTP 服务
#pragma once
#include "config.h"
#include "store.h"
#include "model_router.h"
#include "pipeline.h"
#include "research.h"
#include "direction.h"

namespace qq {

int run_server(Config& cfg, Store& store, ModelRouter& router, Pipeline& pipe,
               ResearchEngine& research, DirectionEngine& direction);

// 桌面模式下附带的后台 HTTP 服务（供手机/平板局域网访问）
bool start_server_bg(Config& cfg, Store& store, ModelRouter& router, Pipeline& pipe,
                     ResearchEngine& research, DirectionEngine& direction);
bool server_bg_running();
void stop_server_bg();

} // namespace qq
