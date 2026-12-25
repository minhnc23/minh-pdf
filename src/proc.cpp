// Chạy tiến trình con không cửa sổ, nối stdin và stdout.
#include "app.h"

bool Child::start(const std::wstring& cmdline, const std::wstring& dir, const std::wstring& env) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE ir = nullptr, ow = nullptr, nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    bool ok = nul != INVALID_HANDLE_VALUE && CreatePipe(&ir, &in, &sa, 1 << 20) && CreatePipe(&out, &ow, &sa, 1 << 16);
    if (ok) {
        SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
        // Chỉ cho kế thừa đúng ba đầu nối, để các tiến trình con không giữ đầu nối của nhau.
        STARTUPINFOEXW si{};
        HANDLE list[] = {ir, ow, nul};
        SIZE_T n = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &n);
        std::vector<uint8_t> mem(n);
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = ir;
        si.StartupInfo.hStdOutput = ow;
        si.StartupInfo.hStdError = nul;
        si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)mem.data();
        ok = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &n) &&
             UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof list, nullptr, nullptr);
        PROCESS_INFORMATION pi{};
        std::wstring c = cmdline;
        ok = ok && CreateProcessW(nullptr, c.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                  env.empty() ? nullptr : (void*)env.data(), dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
        if (ok) {
            // Gom vào một nhóm để khi dừng thì mọi tiến trình cháu cũng dừng theo.
            proc = pi.hProcess;
            job = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (job) { SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li); AssignProcessToJobObject(job, proc); }
            ResumeThread(pi.hThread);
            CloseHandle(pi.hThread);
        }
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    if (ir) CloseHandle(ir);
    if (ow) CloseHandle(ow);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return ok;
}
bool Child::write(const void* p, size_t n) {
    auto* b = (const char*)p;
    while (n) {
        DWORD k = 0;
        if (!WriteFile(in, b, (DWORD)std::min<size_t>(n, 1 << 20), &k, nullptr) || !k) return false;
        b += k;
        n -= k;
    }
    return true;
}
void Child::closeIn() { if (in) CloseHandle(in); in = nullptr; }
bool Child::line(std::string& s) {
    for (;;) {
        size_t e = buf.find('\n', scan);
        if (e != std::string::npos) {
            s.assign(buf, 0, e);
            buf.erase(0, e + 1);
            scan = 0;
            if (!s.empty() && s.back() == '\r') s.pop_back();
            return true;
        }
        scan = buf.size();
        char t[16384];
        DWORD k = 0;
        if (!ReadFile(out, t, sizeof t, &k, nullptr) || !k) {
            if (buf.empty()) return false;
            s.swap(buf);
            buf.clear();
            scan = 0;
            return true;
        }
        buf.append(t, k);
    }
}
void Child::kill() {
    if (job) TerminateJobObject(job, 1);
    if (proc) TerminateProcess(proc, 1);
}
int Child::wait(DWORD ms) {
    DWORD c = (DWORD)-1;
    if (proc && WaitForSingleObject(proc, ms) == WAIT_OBJECT_0) GetExitCodeProcess(proc, &c);
    return (int)c;
}
Child::~Child() {
    closeIn();
    if (out) CloseHandle(out);
    if (job) CloseHandle(job);
    if (proc) CloseHandle(proc);
}
