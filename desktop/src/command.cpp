#include "command.h"

#include <SDL3/SDL.h>

namespace rp {

std::string runCommand(const std::vector<std::string>& command, const std::string& input) {
    std::vector<const char*> args;
    for (const auto& a : command) args.push_back(a.c_str());
    args.push_back(nullptr);
    const auto p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    // Keeps Windows from opening a terminal for it.
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process* const process = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    if (!process) return {};
    if (SDL_IOStream* const in = SDL_GetProcessInput(process)) {
        SDL_WriteIO(in, input.data(), input.size());
        SDL_CloseIO(in);
    }
    size_t size = 0;
    std::string out;
    if (void* const data = SDL_ReadProcess(process, &size, nullptr)) {
        out.assign(static_cast<const char*>(data), size);
        SDL_free(data);
    }
    SDL_DestroyProcess(process);
    return out;
}

}  // namespace rp
