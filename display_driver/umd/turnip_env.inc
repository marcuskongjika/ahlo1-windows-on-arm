// SPDX-License-Identifier: MPL-2.0
// Settings for Turnip: DWM has no environment of its own. Both use the same C library, so _putenv_s reaches it
static void AhloTurnipEnv()
{
    WCHAR v[128];
    GetPrivateProfileStringW(L"umd", L"TuDebug", L"sysmem,noubwc", v, 128, L"C:\\ProgramData\\AhloDisp\\umd.cfg");
    char a[128]; int i = 0;
    for (; v[i] && i < 127; ++i) a[i] = (char)v[i];
    a[i] = 0;
    if (!getenv("TU_DEBUG") && a[0]) _putenv_s("TU_DEBUG", a);
    if (!getenv("MESA_SHADER_CACHE_DISABLE")) _putenv_s("MESA_SHADER_CACHE_DISABLE", "true");
}
