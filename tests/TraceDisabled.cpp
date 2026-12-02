// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
#include "Trace.h"

int main() {
    int evaluations = 0;
    CYPAKYR_TRACE_SCOPE((++evaluations, "scope"));
    CYPAKYR_TRACE_THREAD((++evaluations, "thread"));
    CYPAKYR_TRACE_EVENT((++evaluations, "event"));
    CYPAKYR_TRACE_LOG(Error, "category", (++evaluations, "message"));
    CYPAKYR_TRACE_COUNTER_ADD(undefinedCounter, ++evaluations);
    CYPAKYR_TRACE_VALUE_SET(undefinedValue, ++evaluations);
    return evaluations == 0 ? 0 : 1;
}
