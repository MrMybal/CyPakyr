// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Private instrumentation only. Public headers and dependency sources stay independent.
#pragma once

// Without an explicit CYPAKYR_TRACE_ENABLED the trace follows CYINSIGHTLIB_ENABLED, so that a host compiling
// CyInsightLib in or out per configuration (Cyngine) gets CyPakyr's trace exactly when it has its own.
#ifndef CYPAKYR_TRACE_ENABLED
#if defined(CYINSIGHTLIB_ENABLED) && CYINSIGHTLIB_ENABLED
#define CYPAKYR_TRACE_ENABLED 1
#else
#define CYPAKYR_TRACE_ENABLED 0
#endif
#endif

#if CYPAKYR_TRACE_ENABLED
#include <CyInsightLib/Macros.hpp>
#if !CYINSIGHTLIB_ENABLED
#error "CYPAKYR_TRACE requires an enabled common CyInsightLib runtime"
#endif
#define CYPAKYR_TRACE_SCOPE(name) CYI_SCOPE(name)
#define CYPAKYR_TRACE_THREAD(name) CYI_THREAD_NAME(name)
#define CYPAKYR_TRACE_EVENT(name) CYI_EVENT(name)
#define CYPAKYR_TRACE_LOG(level, category, message) CYI_LOG(level, category, message)
#define CYPAKYR_TRACE_COUNTER_DEFINE(id, name, unit) CYI_COUNTER_DEFINE(id, name, unit)
#define CYPAKYR_TRACE_COUNTER_ADD(id, value) CYI_COUNTER_ADD(id, value)
#define CYPAKYR_TRACE_VALUE_DEFINE(id, name, unit, type) CYI_VALUE_DEFINE(id, name, unit, type)
#define CYPAKYR_TRACE_VALUE_SET(id, value) CYI_VALUE_SET(id, value)
#else
#define CYPAKYR_TRACE_SCOPE(...) ((void)0)
#define CYPAKYR_TRACE_THREAD(...) ((void)0)
#define CYPAKYR_TRACE_EVENT(...) ((void)0)
#define CYPAKYR_TRACE_LOG(...) ((void)0)
#define CYPAKYR_TRACE_COUNTER_DEFINE(...) static_assert(true, "")
#define CYPAKYR_TRACE_COUNTER_ADD(...) ((void)0)
#define CYPAKYR_TRACE_VALUE_DEFINE(...) static_assert(true, "")
#define CYPAKYR_TRACE_VALUE_SET(...) ((void)0)
#endif
