/*
 * rea.exe - Windows x64 launcher for the portable REA install.
 *
 * Dispatches the extended audio commands to the bundled Node/Python
 * runtimes and forwards every original REA command to the untouched
 * rea-agents CLI. No command is simulated: each branch executes the
 * real tool with the caller's arguments.
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MAX_CMDLINE 32767

static void die(const wchar_t* message, int code)
{
    fwprintf(stderr, L"rea.exe: %ls\n", message);
    exit(code);
}

static size_t append_quoted(wchar_t* dst, size_t len, size_t cap, const wchar_t* arg)
{
    int backslashes = 0;
    const wchar_t* p;
    if (len + 1 < cap) dst[len++] = L'"';
    for (p = arg;; ++p)
    {
        if (*p == L'\\')
        {
            ++backslashes;
        }
        else if (*p == L'"')
        {
            int i;
            for (i = 0; i < backslashes * 2 + 1 && len + 1 < cap; ++i) dst[len++] = L'\\';
            if (len + 1 < cap) dst[len++] = L'"';
            backslashes = 0;
        }
        else if (*p == L'\0')
        {
            int i;
            for (i = 0; i < backslashes * 2 && len + 1 < cap; ++i) dst[len++] = L'\\';
            break;
        }
        else
        {
            int i;
            for (i = 0; i < backslashes && len + 1 < cap; ++i) dst[len++] = L'\\';
            backslashes = 0;
            if (len + 1 < cap) dst[len++] = *p;
        }
    }
    if (len + 1 < cap) dst[len++] = L'"';
    dst[len] = L'\0';
    return len;
}

static int file_exists(const wchar_t* path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static int is_audio_node_command(const wchar_t* command)
{
    return wcscmp(command, L"audio-measure") == 0 ||
           wcscmp(command, L"audio-dynamics") == 0 ||
           wcscmp(command, L"audio-response") == 0 ||
           wcscmp(command, L"audio-probes") == 0;
}

static int is_audio_python_command(const wchar_t* command)
{
    return wcscmp(command, L"audio-render") == 0 ||
           wcscmp(command, L"audio-suite") == 0 ||
           wcscmp(command, L"audio-host-check") == 0 ||
           wcscmp(command, L"audio-campaign") == 0 ||
           wcscmp(command, L"audio-native-suite") == 0;
}

static void join_path(wchar_t* dst, size_t cap, const wchar_t* left, const wchar_t* right)
{
    _snwprintf(dst, cap, L"%ls\\%ls", left, right);
    dst[cap - 1] = L'\0';
}

static void derive_root(const wchar_t* exe, wchar_t* root, size_t cap)
{
    wchar_t* slash;
    wcsncpy(root, exe, cap);
    root[cap - 1] = L'\0';
    slash = wcsrchr(root, L'\\');
    if (slash == NULL) die(L"cannot resolve executable directory", 10);
    *slash = L'\0';
    slash = wcsrchr(root, L'\\');
    if (slash == NULL) die(L"cannot resolve portable root", 10);
    *slash = L'\0';
}

static void execute(const wchar_t* program, int argc, wchar_t** argv, int first_arg, const wchar_t* prefix_script)
{
    wchar_t cmdline[MAX_CMDLINE];
    size_t len = 0;
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    DWORD exit_code = 1;
    int i;

    cmdline[0] = L'\0';
    len = append_quoted(cmdline, len, MAX_CMDLINE, program);
    if (prefix_script != NULL)
    {
        if (len + 1 < MAX_CMDLINE) { cmdline[len++] = L' '; cmdline[len] = L'\0'; }
        len = append_quoted(cmdline, len, MAX_CMDLINE, prefix_script);
    }
    for (i = first_arg; i < argc; ++i)
    {
        if (len + 1 < MAX_CMDLINE) { cmdline[len++] = L' '; cmdline[len] = L'\0'; }
        len = append_quoted(cmdline, len, MAX_CMDLINE, argv[i]);
    }

    {
        DWORD debug_length = GetEnvironmentVariableW(L"REA_LAUNCHER_DEBUG", NULL, 0);
        if (debug_length > 0)
        {
            fwprintf(stderr, L"rea.exe debug: program=%ls\ncmdline=%ls\n", program, cmdline);
            fflush(stderr);
        }
    }

    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    ZeroMemory(&process, sizeof(process));
    if (!CreateProcessW(program, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process))
    {
        fwprintf(stderr, L"rea.exe: CreateProcess failed for %ls (error %lu)\n", program, GetLastError());
        exit(11);
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    exit((int)exit_code);
}

int main(int argc, char** argv)
{
    wchar_t exe[MAX_PATH * 4];
    wchar_t* wargv[512];
    wchar_t* command;
    wchar_t root[MAX_PATH * 4];
    wchar_t node[MAX_PATH * 4];
    wchar_t python[MAX_PATH * 4];
    wchar_t script[MAX_PATH * 4];
    wchar_t audio_dir[MAX_PATH * 4];
    wchar_t rea_script[MAX_PATH * 4];
    LPWSTR* parsed;
    int parsed_count = 0;
    int i;
    DWORD length;

    length = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0])));
    if (length == 0 || length >= sizeof(exe) / sizeof(exe[0]))
        die(L"cannot resolve own path", 10);
    derive_root(exe, root, sizeof(root) / sizeof(root[0]));

    parsed = CommandLineToArgvW(GetCommandLineW(), &parsed_count);
    if (parsed == NULL || parsed_count < 1) die(L"cannot parse command line", 10);
    for (i = 0; i < parsed_count && i < 512; ++i) wargv[i] = parsed[i];
    argc = parsed_count < 512 ? parsed_count : 512;

    join_path(audio_dir, sizeof(audio_dir) / sizeof(audio_dir[0]), root, L"extensions\\audio");
    join_path(node, sizeof(node) / sizeof(node[0]), root, L"runtime\\node-win-x64\\node.exe");
    if (!file_exists(node))
        join_path(node, sizeof(node) / sizeof(node[0]), root, L"runtime\\node\\bin\\node.exe");
    join_path(python, sizeof(python) / sizeof(python[0]), root, L"runtime\\python312\\python.exe");
    join_path(rea_script, sizeof(rea_script) / sizeof(rea_script[0]), root,
              L"runtime\\npm\\node_modules\\rea-agents\\scripts\\rea.mjs");

    {
        DWORD env_length = GetEnvironmentVariableW(L"REA_NODE", NULL, 0);
        if (env_length > 0)
        {
            wchar_t* override = (wchar_t*)malloc(sizeof(wchar_t) * env_length);
            if (override != NULL && GetEnvironmentVariableW(L"REA_NODE", override, env_length) > 0)
                wcsncpy(node, override, MAX_PATH * 4);
            free(override);
        }
    }
    {
        DWORD env_length = GetEnvironmentVariableW(L"REA_AUDIO_PYTHON", NULL, 0);
        if (env_length > 0)
        {
            wchar_t* override = (wchar_t*)malloc(sizeof(wchar_t) * env_length);
            if (override != NULL && GetEnvironmentVariableW(L"REA_AUDIO_PYTHON", override, env_length) > 0)
                wcsncpy(python, override, MAX_PATH * 4);
            free(override);
        }
    }

    if (!file_exists(node)) die(L"bundled Node runtime is missing", 12);
    if (!file_exists(rea_script)) die(L"REA CLI entrypoint is missing", 12);

    command = argc >= 2 ? wargv[1] : NULL;

    if (command != NULL && is_audio_node_command(command))
    {
        _snwprintf(script, sizeof(script) / sizeof(script[0]), L"%ls\\%ls.mjs", audio_dir, command);
        if (!file_exists(script)) die(L"audio script is missing", 12);
        execute(node, argc, wargv, 2, script);
    }
    if (command != NULL && is_audio_python_command(command))
    {
        _snwprintf(script, sizeof(script) / sizeof(script[0]), L"%ls\\%ls.py", audio_dir, command);
        if (!file_exists(script)) die(L"audio script is missing", 12);
        if (!file_exists(python)) die(L"bundled Python runtime is missing", 12);
        execute(python, argc, wargv, 2, script);
    }

    execute(node, argc, wargv, 1, rea_script);
    return 0;
}
