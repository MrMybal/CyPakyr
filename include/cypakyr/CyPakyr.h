// CyPakyr — Copyright (c) 2026 MrMybal CyberAlien — MIT License
// Umbrella header.
#pragma once

#include "cypakyr/core/ByteSource.h"
#include "cypakyr/core/Hash.h"
#include "cypakyr/core/Status.h"
#include "cypakyr/core/Types.h"
#include "cypakyr/core/Uuid.h"
#include "cypakyr/core/Version.h"

#include "cypakyr/vfs/MountPoint.h"
#include "cypakyr/vfs/VirtualPath.h"
#include "cypakyr/vfs/Vfs.h"
#include "cypakyr/vfs/FileWatcher.h"
#if defined(__ANDROID__)
#include "cypakyr/vfs/AndroidApkMount.h"
#endif

#include "cypakyr/io/AsyncIoQueue.h"
#include "cypakyr/io/CancelToken.h"
#include "cypakyr/io/IoExecutor.h"
#include "cypakyr/io/IoTelemetry.h"

#include "cypakyr/assets/AssetHandle.h"
#include "cypakyr/assets/AssetLoader.h"
#include "cypakyr/assets/AssetManager.h"
#include "cypakyr/assets/AssetMeta.h"
#include "cypakyr/assets/AssetRegistry.h"
#include "cypakyr/assets/MemoryBudget.h"

#include "cypakyr/pak/PakCompressor.h"
#include "cypakyr/pak/PakFormat.h"
#include "cypakyr/pak/PakReader.h"
#include "cypakyr/pak/PakWriter.h"
