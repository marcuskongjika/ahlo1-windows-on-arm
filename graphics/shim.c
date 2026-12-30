// SPDX-License-Identifier: MPL-2.0
// vulkan-1.dll for one program: hands everything to vulkan_freedreno.dll in the same folder. Not the Khronos loader, no layers, one GPU
#include <windows.h>
#include <string.h>
#include <vulkan/vulkan.h>
typedef PFN_vkVoidFunction (VKAPI_PTR *GET)(VkInstance, const char *);
static INIT_ONCE Once = INIT_ONCE_STATIC_INIT; static GET Icd; static VkInstance Last; static HMODULE Me;
static BOOL CALLBACK load(PINIT_ONCE o, PVOID a, PVOID *b)
{
	WCHAR p[MAX_PATH], *s; GetModuleFileNameW(Me, p, MAX_PATH); if (!(s = wcsrchr(p, L'\\')) || s - p > MAX_PATH - 40) return TRUE; wcscpy(s + 1, L"vulkan_freedreno.dll");
	HMODULE m = LoadLibraryW(p); if (!m) return TRUE;
	VkResult (VKAPI_PTR *n)(uint32_t *) = (void *)GetProcAddress(m, "vk_icdNegotiateLoaderICDInterfaceVersion"); uint32_t v = 5; if (n) n(&v);
	Icd = (GET)GetProcAddress(m, "vk_icdGetInstanceProcAddr"); return TRUE;
}
static GET icd(void) { InitOnceExecuteOnce(&Once, load, NULL, NULL); return Icd; }
#define E __declspec(dllexport)
E VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *i, const VkAllocationCallbacks *a, VkInstance *o)
{
	if (!icd()) return VK_ERROR_INCOMPATIBLE_DRIVER;
	PFN_vkCreateInstance f = (PFN_vkCreateInstance)Icd(NULL, "vkCreateInstance"); VkResult r = f ? f(i, a, o) : VK_ERROR_INCOMPATIBLE_DRIVER; if (!r) Last = *o; return r;
}
E VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d, const char *n)
{
	PFN_vkGetDeviceProcAddr f = icd() && Last ? (PFN_vkGetDeviceProcAddr)Icd(Last, "vkGetDeviceProcAddr") : NULL; return f ? f(d, n) : NULL;
}
E VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char *n)
{
	if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
	if (!strcmp(n, "vkCreateInstance")) return (PFN_vkVoidFunction)vkCreateInstance;
	PFN_vkVoidFunction f = icd() ? Icd(i, n) : NULL;
	if (!f && !strcmp(n, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
	if (!f && GetEnvironmentVariableA("AHLO_VK_LOG", NULL, 0)) { char t[200]; DWORD w; int l = wsprintfA(t, "vulkan-1: no %s (instance %d)\r\n", n, i != NULL); WriteFile(GetStdHandle(STD_ERROR_HANDLE), t, l, &w, NULL); }
	return f;
}
E VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *l, uint32_t *c, VkExtensionProperties *p)
{
	PFN_vkEnumerateInstanceExtensionProperties f = icd() ? (void *)Icd(NULL, "vkEnumerateInstanceExtensionProperties") : NULL; return f ? f(l, c, p) : VK_ERROR_INCOMPATIBLE_DRIVER;
}
E VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *c, VkLayerProperties *p) { *c = 0; return VK_SUCCESS; }
E VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *v)
{
	PFN_vkEnumerateInstanceVersion f = icd() ? (void *)Icd(NULL, "vkEnumerateInstanceVersion") : NULL; if (!f) { *v = VK_API_VERSION_1_0; return VK_SUCCESS; } return f(v);
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD w, LPVOID r) { if (w == DLL_PROCESS_ATTACH) { Me = h; DisableThreadLibraryCalls(h); } return TRUE; }
