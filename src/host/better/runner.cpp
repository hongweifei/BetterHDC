#include "runner.h"

#include <uv.h>

#include <csignal>
#include <cstring>
#include <string>

namespace Hdc {
namespace Better {

namespace {

constexpr size_t MaxOutputBytes = 16 * 1024 * 1024;

struct ProcessContext {
    uv_loop_t loop;
    uv_process_t process;
    uv_pipe_t stdinPipe;
    uv_pipe_t stdoutPipe;
    uv_pipe_t stderrPipe;
    uv_timer_t timer;
    uv_write_t writeRequest;
    ProcessResult *result = nullptr;
    std::string input;
    bool stdinOpen = false;
    bool timerOpen = false;
};

void AppendOutput(ProcessContext *context, const char *data, size_t size)
{
    if (context == nullptr || context->result == nullptr) {
        return;
    }
    if (context->result->output.size() + size <= MaxOutputBytes) {
        context->result->output.append(data, size);
    }
}

void AppendError(ProcessContext *context, const char *data, size_t size)
{
    if (context == nullptr || context->result == nullptr) {
        return;
    }
    if (context->result->error.size() + size <= MaxOutputBytes) {
        context->result->error.append(data, size);
    }
}

void OnAlloc(uv_handle_t *, size_t suggestedSize, uv_buf_t *buffer)
{
    *buffer = uv_buf_init(new char[suggestedSize], static_cast<unsigned int>(suggestedSize));
}

void OnRead(uv_stream_t *stream, ssize_t size, const uv_buf_t *buffer)
{
    auto *context = static_cast<ProcessContext *>(stream->data);
    if (size > 0) {
        if (stream == reinterpret_cast<uv_stream_t *>(&context->stdoutPipe)) {
            AppendOutput(context, buffer->base, static_cast<size_t>(size));
        } else {
            AppendError(context, buffer->base, static_cast<size_t>(size));
        }
    }
    delete[] buffer->base;
    if (size < 0) {
        uv_close(reinterpret_cast<uv_handle_t *>(stream), nullptr);
    }
}

void OnWriteEnd(uv_write_t *request, int)
{
    auto *context = static_cast<ProcessContext *>(request->data);
    if (context != nullptr && context->stdinOpen) {
        context->stdinOpen = false;
        uv_close(reinterpret_cast<uv_handle_t *>(&context->stdinPipe), nullptr);
    }
}

void OnExit(uv_process_t *process, int64_t exitStatus, int termSignal)
{
    auto *context = static_cast<ProcessContext *>(process->data);
    if (context != nullptr && context->result != nullptr) {
        context->result->exitCode = termSignal != 0 ? 128 + termSignal : static_cast<int>(exitStatus);
    }
    if (context != nullptr && context->timerOpen) {
        context->timerOpen = false;
        uv_close(reinterpret_cast<uv_handle_t *>(&context->timer), nullptr);
    }
    uv_close(reinterpret_cast<uv_handle_t *>(process), nullptr);
}

void OnTimeout(uv_timer_t *timer)
{
    auto *context = static_cast<ProcessContext *>(timer->data);
    if (context == nullptr || context->result == nullptr) {
        return;
    }
    context->result->timedOut = true;
    uv_process_kill(&context->process, SIGTERM);
}

}  // namespace

ProcessResult RunProcess(const std::vector<std::string> &arguments, int timeoutSeconds, const std::string &input)
{
    ProcessResult result;
    if (arguments.empty()) {
        result.error = "empty command";
        return result;
    }
    if (timeoutSeconds <= 0) {
        timeoutSeconds = 60;
    }

    ProcessContext context;
    context.result = &result;
    context.input = input;
    uv_loop_init(&context.loop);

    std::vector<std::string> storage = arguments;
    std::vector<char *> argv;
    argv.reserve(storage.size() + 1);
    for (auto &item : storage) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);

    uv_pipe_init(&context.loop, &context.stdinPipe, 0);
    uv_pipe_init(&context.loop, &context.stdoutPipe, 0);
    uv_pipe_init(&context.loop, &context.stderrPipe, 0);
    context.stdinPipe.data = &context;
    context.stdoutPipe.data = &context;
    context.stderrPipe.data = &context;

    uv_process_options_t options = {};
    options.file = argv[0];
    options.args = argv.data();
    options.exit_cb = OnExit;
    options.flags = UV_PROCESS_WINDOWS_HIDE;

    uv_stdio_container_t stdio[3] = {};
    if (input.empty()) {
        stdio[0].flags = UV_IGNORE;
    } else {
        stdio[0].flags = static_cast<uv_stdio_flags>(UV_CREATE_PIPE | UV_READABLE_PIPE);
        stdio[0].data.stream = reinterpret_cast<uv_stream_t *>(&context.stdinPipe);
        context.stdinOpen = true;
    }
    stdio[1].flags = static_cast<uv_stdio_flags>(UV_CREATE_PIPE | UV_WRITABLE_PIPE);
    stdio[1].data.stream = reinterpret_cast<uv_stream_t *>(&context.stdoutPipe);
    stdio[2].flags = static_cast<uv_stdio_flags>(UV_CREATE_PIPE | UV_WRITABLE_PIPE);
    stdio[2].data.stream = reinterpret_cast<uv_stream_t *>(&context.stderrPipe);
    options.stdio = stdio;
    options.stdio_count = 3;

    context.process.data = &context;
    int status = uv_spawn(&context.loop, &context.process, &options);
    if (status != 0) {
        result.error = uv_strerror(status);
        context.stdinOpen = false;
        uv_close(reinterpret_cast<uv_handle_t *>(&context.stdinPipe), nullptr);
        uv_close(reinterpret_cast<uv_handle_t *>(&context.stdoutPipe), nullptr);
        uv_close(reinterpret_cast<uv_handle_t *>(&context.stderrPipe), nullptr);
        uv_run(&context.loop, UV_RUN_DEFAULT);
        uv_loop_close(&context.loop);
        return result;
    }
    result.started = true;

    uv_read_start(reinterpret_cast<uv_stream_t *>(&context.stdoutPipe), OnAlloc, OnRead);
    uv_read_start(reinterpret_cast<uv_stream_t *>(&context.stderrPipe), OnAlloc, OnRead);

    uv_timer_init(&context.loop, &context.timer);
    context.timer.data = &context;
    context.timerOpen = true;
    uv_timer_start(&context.timer, OnTimeout, static_cast<uint64_t>(timeoutSeconds) * 1000, 0);

    if (context.stdinOpen) {
        uv_buf_t buffer = uv_buf_init(context.input.data(), static_cast<unsigned int>(context.input.size()));
        context.writeRequest.data = &context;
        int writeStatus = uv_write(&context.writeRequest, reinterpret_cast<uv_stream_t *>(&context.stdinPipe),
                                   &buffer, 1, OnWriteEnd);
        if (writeStatus != 0) {
            result.error = uv_strerror(writeStatus);
            context.stdinOpen = false;
            uv_close(reinterpret_cast<uv_handle_t *>(&context.stdinPipe), nullptr);
        }
    }

    uv_run(&context.loop, UV_RUN_DEFAULT);
    uv_loop_close(&context.loop);
    return result;
}

}  // namespace Better
}  // namespace Hdc
