#include "cloader/details/Config.h"

#ifdef CLOADER_PLATFORM_UNIX

#include "details/NativeLoader.h"

#include "cloader/ClassLoader.h"
#include "cloader/Exception.h"
#include "cloader/details/Logging.h"

#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <dlfcn.h>

namespace
{

struct LibraryHandleInfo
{
    void* Handle;
    int RefCount;
    std::filesystem::path Filepath;
};

std::unordered_map<void*, LibraryHandleInfo> sHandleToLibraryInfo;

LibraryHandleInfo GetHandleInfo(void* handle)
{
    auto it = sHandleToLibraryInfo.find(handle);
    if (it == sHandleToLibraryInfo.end())
    {
        throw cloader::InvalidArgumentException("Invalid library handle");
    }
    return it->second;
}

LibraryHandleInfo FindHandleWithFilepath(const std::filesystem::path& filepath)
{
    for (const auto& [handle, info] : sHandleToLibraryInfo)
    {
        if (info.Filepath == filepath)
        {
            return info;
        }
    }
    return { nullptr, 0, std::filesystem::path() };
}

void IncreaseRefCount(void* handle, const std::filesystem::path& filepath)
{
    auto it = sHandleToLibraryInfo.find(handle);
    if (it == sHandleToLibraryInfo.end())
    {
        sHandleToLibraryInfo[handle] = { handle, 1, filepath };
    }
    else
    {
        if (it->second.Filepath != filepath)
        {
            throw cloader::InvalidArgumentException(
                std::format("Library handle '{}' is already associated with a different filepath '{}'", handle,
                            it->second.Filepath.string()));
        }
        it->second.RefCount++;
    }
}

LibraryHandleInfo DecreaseRefCount(void* handle)
{
    auto it = sHandleToLibraryInfo.find(handle);
    if (it == sHandleToLibraryInfo.end())
    {
        throw cloader::InvalidArgumentException(
            std::format("Library handle '{}' is not associated with any loaded library", handle));
    }
    it->second.RefCount--;
    LibraryHandleInfo info = it->second;
    if (it->second.RefCount <= 0)
    {
        sHandleToLibraryInfo.erase(it);
    }
    return info;
}

} // namespace

namespace cloader::details
{

void* LoadLibraryFromFile(const char* filepath)
{
    if (!filepath || !*filepath)
    {
        throw cloader::InvalidArgumentException("Path to the library cannot be null or empty");
    }

    std::filesystem::path path;
    try
    {
        path = std::filesystem::canonical(filepath);
    }
    catch (const std::filesystem::filesystem_error& e)
    {
        logging::LogError(std::format("Failed to load library '{}': {}", filepath, e.what()));
        throw cloader::FileNotFoundException(filepath);
    }

    LibraryHandleInfo info = FindHandleWithFilepath(path);
    if (!info.Handle)
    {
        dlerror(); // clear existing errors
        void* handle = dlopen(filepath, RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
        {
            logging::LogError(std::format("Failed to load library '{}': {}", filepath, dlerror()));
            throw cloader::FileNotFoundException(filepath);
        }
        info.Handle = handle;
    }
    IncreaseRefCount(info.Handle, path);

    logging::LogDebug(std::format("Library loaded: '{}'", filepath));

    return info.Handle;
}

void UnloadLibrary(void* handle) noexcept
{
    if (!handle)
    {
        return;
    }

    LibraryHandleInfo info = DecreaseRefCount(handle);
    if (info.RefCount > 0)
    {
        return;
    }

    if (dlclose(handle) != 0)
    {
        logging::LogError(std::format("Failed to unload library '{}': {}", info.Filepath.string(), dlerror()));
    }
    else
    {
        logging::LogDebug(std::format("Library unloaded: '{}'", info.Filepath.string()));
    }
}

void* LoadSymbolFromLibrary(void* handle, const char* symbolName)
{
    if (!handle)
    {
        throw cloader::InvalidArgumentException("Library handle cannot be null");
    }
    if (!symbolName || !*symbolName)
    {
        throw cloader::InvalidArgumentException("Symbol name cannot be null or empty");
    }

    logging::LogDebug(std::format("Resolving symbol '{}'", symbolName));
    void* symbol = dlsym(handle, symbolName);
    if (!symbol)
    {
        LibraryHandleInfo info = GetHandleInfo(handle);
        logging::LogWarning(std::format("Failed to resolve symbol '{}' in library '{}': {}", symbolName,
                                        info.Filepath.string(), dlerror()));
    }
    return symbol;
}

} // namespace cloader::details

#endif
