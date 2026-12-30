// SPDX-License-Identifier: MPL-2.0
// gpudemo [test]: first the driver directly, then a cube through Mesa's Vulkan driver next to this file. "test" ends without the window
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <vulkan/vulkan.h>
#include "../../gpu_driver/ahlogpu_ioctl.h"
#include "vert.h"
#include "frag.h"
#define SIDE 512
static FILE *Out;
static void say(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); if (Out) { va_start(a, f); vfprintf(Out, f, a); va_end(a); fflush(Out); } }
static const char *Step = "start";
static LONG WINAPI crash(EXCEPTION_POINTERS *e)
{
	HMODULE m = NULL; char n[MAX_PATH] = "?"; void *at = e->ExceptionRecord->ExceptionAddress;
	GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m); if (m) GetModuleFileNameA(m, n, sizeof n);
	say("CRASH in step \"%s\": code %08lx in %s at +%llx", Step, e->ExceptionRecord->ExceptionCode, n, (unsigned long long)((char *)at - (char *)m));
	for (DWORD i = 0; i < e->ExceptionRecord->NumberParameters && i < 4; i++) say(" %llx", (unsigned long long)e->ExceptionRecord->ExceptionInformation[i]);
#if defined(__aarch64__)
	at = (void *)e->ContextRecord->Lr;
#else
	at = e->ExceptionRecord->ExceptionAddress ? NULL : *(void **)e->ContextRecord->Rsp;
#endif
	if (at) { m = NULL; strcpy(n, "?"); GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m); if (m) GetModuleFileNameA(m, n, sizeof n); say(", called from %s +%llx", n, (unsigned long long)((char *)at - (char *)m)); }
	say("\n"); TerminateProcess(GetCurrentProcess(), 9); return EXCEPTION_EXECUTE_HANDLER;
}
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1000.0 * c.QuadPart / f.QuadPart; }
static void bmp(const char *name, const uint32_t *p, int w, int h)
{
	BITMAPFILEHEADER f = { 0x4D42, 54 + 4 * w * h, 0, 0, 54 }; BITMAPINFOHEADER i = { 40, w, -h, 1, 32 }; FILE *o = fopen(name, "wb");
	if (o) { fwrite(&f, 14, 1, o); fwrite(&i, 40, 1, o); fwrite(p, 4, w * h, o); fclose(o); }
}

/* ---- the driver without Mesa ---- */
static HANDLE Dev;
static int call(DWORD code, void *in, DWORD nin, void *out, DWORD nout, DWORD *got) { DWORD n; return DeviceIoControl(Dev, code, in, nin, out, nout, got ? got : &n, NULL); }
static uint32_t odd(uint32_t v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; return (0x9669 >> (v & 15)) & 1; }
static uint32_t *W;
static void p7(uint32_t op, uint32_t n) { *W++ = 0x70000000u | n | odd(n) << 15 | op << 16 | odd(op) << 23; }
static void p4(uint32_t r, uint32_t v) { *W++ = 0x40000001u | odd(1) << 7 | r << 8 | odd(r) << 27; *W++ = v; }
static void box(int x, int y, int w, int h, uint32_t c)
{
	p4(0x8405, x | y << 16); p4(0x8406, (x + w - 1) | (y + h - 1) << 16);
	p4(0x8C2C, c >> 16 & 255); p4(0x8C2D, c >> 8 & 255); p4(0x8C2E, c & 255); p4(0x8C2F, 255); p7(0x26, 0); p7(0x2C, 1); *W++ = 3;
}
static int raw(void)
{
	static char text[33000]; DWORD n = 0; struct ahlogpu_info info; struct ahlogpu_alloc cmd = { .size = 65536 }, pic = { .size = SIDE * SIDE * 4 }; struct { struct ahlogpu_submit s; struct ahlogpu_ib ib; } j = { 0 }; struct ahlogpu_status st; double t; uint32_t *p, bad = 0; static const uint32_t C[4] = { 0xF25022, 0x7FBA00, 0x00A4EF, 0xFFB900 };
	Dev = CreateFileA(AHLOGPU_DEVICE_PATH, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
	if (Dev == INVALID_HANDLE_VALUE) { say("the GPU driver is not there (error %lu). Admin cmd?\n", GetLastError()); return 1; }
	if (call(CTL_CODE(0x8613, 0x806, METHOD_BUFFERED, FILE_ANY_ACCESS), NULL, 0, text, 32768, &n)) say("%.*s", (int)n, text);
	if (!call(IOCTL_AHLOGPU_INFO, NULL, 0, &info, sizeof info, NULL)) { say("INFO: error %lu\n", GetLastError()); return 1; }
	say("chip %08x, version %u\n", info.chip_id, info.abi_version);
	if (!call(IOCTL_AHLOGPU_ALLOC, &cmd, sizeof cmd, &cmd, sizeof cmd, NULL) || !call(IOCTL_AHLOGPU_ALLOC, &pic, sizeof pic, &pic, sizeof pic, NULL)) { say("ALLOC: error %lu\n", GetLastError()); return 1; }
	say("memory %u at %08llx, %u at %08llx\n", cmd.handle, cmd.iova, pic.handle, pic.iova);
	p = (uint32_t *)(uintptr_t)pic.cpu;
	for (int i = 0; i < SIDE * SIDE; i++) bad += p[i] != 0;
	say("fresh memory: %u words not empty\n", bad); bad = 0;
	W = (uint32_t *)(uintptr_t)cmd.cpu;
	p7(0x65, 1); *W++ = 12; p7(0x26, 0); p4(0x8E04, 0x04100000); p4(0x8E01, 1); p4(0x8E07, 0x01000000); p4(0x8C01, 0); p4(0x8C00, 0x00F03080); p4(0x8400, 0x00F03080); p4(0xACC0, 0xF180); p4(0x8C17, 0x30 | 1 << 10); p4(0x8C18, (uint32_t)pic.iova); p4(0x8C19, 0); p4(0x8C1A, SIDE * 4 / 64);
	box(0, 0, SIDE, SIDE, 0x101820); for (int i = 0; i < 4; i++) box(i & 1 ? 264 : 24, i & 2 ? 264 : 24, 224, 224, C[i]);
	p7(0x46, 4); *W++ = 0x1D; *W++ = (uint32_t)cmd.iova + 0xF000; *W++ = 0; *W++ = 1; p7(0x26, 0);
	j.s.ib_count = 1; j.ib.iova = cmd.iova; j.ib.size_dwords = (uint32_t)(W - (uint32_t *)(uintptr_t)cmd.cpu); MemoryBarrier();
	t = ms();
	if (!call(IOCTL_AHLOGPU_SUBMIT, &j, sizeof j, &j.s, sizeof j.s, NULL)) { say("SUBMIT: error %lu\n", GetLastError()); return 1; }
	struct ahlogpu_wait w = { j.s.seqno, 5000 };
	if (!call(IOCTL_AHLOGPU_WAIT, &w, sizeof w, NULL, 0, NULL)) { say("WAIT: error %lu\n", GetLastError()); return 1; }
	t = ms() - t;
	bad = 0; for (int i = 0; i < 4; i++) bad += (p[(i & 2 ? 376 : 136) * SIDE + (i & 1 ? 376 : 136)] & 0xFFFFFF) != C[i]; bad += (p[256 * SIDE + 256] & 0xFFFFFF) != 0x101820;
	call(IOCTL_AHLOGPU_STATUS, NULL, 0, &st, sizeof st, NULL);
	say("job %u done after %.3f ms, last finished %u, faults %u, ticks %llu, %u wrong pixels\n", j.s.seqno, t, st.retired_seqno, st.fault_count, st.gpu_ticks, bad);
	bmp("logo.bmp", p, SIDE, SIDE);
	t = ms(); for (int i = 0; i < 1000; i++) { if (!call(IOCTL_AHLOGPU_SUBMIT, &j, sizeof j, &j.s, sizeof j.s, NULL)) { say("job %d: error %lu\n", i, GetLastError()); return 1; } j.s.ib_count = 1; } w.seqno = j.s.seqno; call(IOCTL_AHLOGPU_WAIT, &w, sizeof w, NULL, 0, NULL); say("1000 logos in %.1f ms\n", ms() - t);
	struct ahlogpu_free f = { cmd.handle }; if (!call(IOCTL_AHLOGPU_FREE, &f, sizeof f, NULL, 0, NULL)) bad++; f.handle = pic.handle; if (!call(IOCTL_AHLOGPU_FREE, &f, sizeof f, NULL, 0, NULL)) bad++;
	CloseHandle(Dev); say(bad ? "DRIVER TEST: SOMETHING IS WRONG\n" : "DRIVER TEST: THE GPU WORKS IN WINDOWS\n"); return bad != 0;
}

/* ---- the same through Vulkan ---- */
typedef PFN_vkVoidFunction (VKAPI_PTR *GET)(VkInstance, const char *);
#define FUNCS(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceMemoryProperties) X(CreateDevice) X(GetDeviceQueue) X(CreateImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(BindImageMemory) X(CreateImageView) X(CreateRenderPass) X(CreateFramebuffer) X(CreateShaderModule) X(CreatePipelineLayout) X(CreateGraphicsPipelines) X(CreateBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) X(MapMemory) X(CreateCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(CmdBeginRenderPass) X(CmdBindPipeline) X(CmdPushConstants) X(CmdDraw) X(CmdEndRenderPass) X(CmdCopyImageToBuffer) X(CmdPipelineBarrier) X(EndCommandBuffer) X(QueueSubmit) X(CreateFence) X(WaitForFences) X(ResetFences) X(DeviceWaitIdle)
#define X(n) static PFN_vk##n n;
FUNCS(X)
#undef X
#define OK(x) do { Step = #x; VkResult r_ = (x); if (r_) { say("%s: Vulkan error %d\n", #x, r_); return 1; } } while (0)
static VkDevice D; static VkQueue Q; static VkCommandBuffer Cb; static VkRenderPass Rp; static VkFramebuffer Fb; static VkPipelineLayout Pl; static VkPipeline Pipe; static VkImage Img; static VkBuffer Buf; static VkFence Fence; static uint32_t *Pix, Shot[SIDE * SIDE]; static VkPhysicalDeviceMemoryProperties Mp;
static uint32_t type(uint32_t bits, uint32_t want) { for (uint32_t i = 0; i < Mp.memoryTypeCount; i++) if (bits >> i & 1 && (Mp.memoryTypes[i].propertyFlags & want) == want) return i; return 0; }
static int setup(void)
{
	char path[MAX_PATH]; HMODULE m; GET get; PFN_vkCreateInstance CreateInstance; VkInstance I; VkPhysicalDevice P; uint32_t n = 1, ver = 5; VkPhysicalDeviceProperties pr; VkMemoryRequirements rq; VkDeviceMemory mem; VkImageView view; VkShaderModule vs, fs; VkCommandPool pool; float one = 1;
	GetModuleFileNameA(NULL, path, sizeof path); strcpy(strrchr(path, '\\') + 1, "vulkan_freedreno.dll"); if (getenv("GPUDEMO_PC")) strcpy(path, "vulkan-1.dll");
	Step = "load the Vulkan DLL"; if (!(m = LoadLibraryA(path))) { say("%s: error %lu\n", path, GetLastError()); return 1; }
	PFN_vkVoidFunction nego = (PFN_vkVoidFunction)GetProcAddress(m, "vk_icdNegotiateLoaderICDInterfaceVersion"); if (nego) ((VkResult (VKAPI_PTR *)(uint32_t *))nego)(&ver);
	if (!(get = (GET)GetProcAddress(m, getenv("GPUDEMO_PC") ? "vkGetInstanceProcAddr" : "vk_icdGetInstanceProcAddr"))) { say("no Vulkan in the DLL\n"); return 1; }
	CreateInstance = (PFN_vkCreateInstance)get(NULL, "vkCreateInstance");
	VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1 }; VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai };
	OK(CreateInstance(&ci, NULL, &I));
#define X(f) if (!(f = (PFN_vk##f)get(I, "vk" #f))) { say("vk" #f " is missing\n"); return 1; }
	FUNCS(X)
#undef X
	Step = "look for the GPU"; VkResult r = EnumeratePhysicalDevices(I, &n, &P); if (r < 0 || !n) { say("Vulkan sees no GPU (%d)\n", r); return 1; }
	GetPhysicalDeviceProperties(P, &pr); GetPhysicalDeviceMemoryProperties(P, &Mp); say("Vulkan %u.%u.%u: %s, driver %08x\n", VK_VERSION_MAJOR(pr.apiVersion), VK_VERSION_MINOR(pr.apiVersion), VK_VERSION_PATCH(pr.apiVersion), pr.deviceName, pr.driverVersion);
	VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &one }; VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
	OK(CreateDevice(P, &di, NULL, &D)); GetDeviceQueue(D, 0, 0, &Q);
	VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM, .extent = { SIDE, SIDE, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT }; OK(CreateImage(D, &ii, NULL, &Img));
	GetImageMemoryRequirements(D, Img, &rq); VkMemoryAllocateInfo ma = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = rq.size, .memoryTypeIndex = type(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) }; OK(AllocateMemory(D, &ma, NULL, &mem)); OK(BindImageMemory(D, Img, mem, 0));
	VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = Img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ii.format, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } }; OK(CreateImageView(D, &vi, NULL, &view));
	VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SIDE * SIDE * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT }; OK(CreateBuffer(D, &bi, NULL, &Buf)); GetBufferMemoryRequirements(D, Buf, &rq); ma.allocationSize = rq.size; ma.memoryTypeIndex = type(rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT); OK(AllocateMemory(D, &ma, NULL, &mem)); OK(BindBufferMemory(D, Buf, mem, 0)); OK(MapMemory(D, mem, 0, VK_WHOLE_SIZE, 0, (void **)&Pix));
	VkAttachmentDescription at = { 0, ii.format, 1, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL }; VkAttachmentReference ar = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL }; VkSubpassDescription sp = { .colorAttachmentCount = 1, .pColorAttachments = &ar };
	VkSubpassDependency dep = { 0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0 };
	VkRenderPassCreateInfo ri = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at, .subpassCount = 1, .pSubpasses = &sp, .dependencyCount = 1, .pDependencies = &dep }; OK(CreateRenderPass(D, &ri, NULL, &Rp));
	VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = Rp, .attachmentCount = 1, .pAttachments = &view, .width = SIDE, .height = SIDE, .layers = 1 }; OK(CreateFramebuffer(D, &fi, NULL, &Fb));
	VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof vert_spv, .pCode = vert_spv }; OK(CreateShaderModule(D, &si, NULL, &vs)); si.codeSize = sizeof frag_spv; si.pCode = frag_spv; OK(CreateShaderModule(D, &si, NULL, &fs));
	VkPushConstantRange pc = { VK_SHADER_STAGE_VERTEX_BIT, 0, 64 }; VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc }; OK(CreatePipelineLayout(D, &li, NULL, &Pl));
	VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" } };
	VkPipelineVertexInputStateCreateInfo in = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO }; VkPipelineInputAssemblyStateCreateInfo as = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST }; VkViewport vw = { 0, 0, SIDE, SIDE, 0, 1 }; VkRect2D sc = { { 0, 0 }, { SIDE, SIDE } }; VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vw, .scissorCount = 1, .pScissors = &sc };
	VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .cullMode = VK_CULL_MODE_BACK_BIT, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1 }; VkPipelineMultisampleStateCreateInfo ms_ = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 }; VkPipelineColorBlendAttachmentState ba = { .colorWriteMask = 15 }; VkPipelineColorBlendStateCreateInfo bs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba };
	VkGraphicsPipelineCreateInfo gi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st, .pVertexInputState = &in, .pInputAssemblyState = &as, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms_, .pColorBlendState = &bs, .layout = Pl, .renderPass = Rp }; OK(CreateGraphicsPipelines(D, VK_NULL_HANDLE, 1, &gi, NULL, &Pipe)); say("shaders compiled\n");
	VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; OK(CreateCommandPool(D, &pi, NULL, &pool)); VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1 }; OK(AllocateCommandBuffers(D, &ca, &Cb)); VkFenceCreateInfo ei = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; OK(CreateFence(D, &ei, NULL, &Fence));
	return 0;
}
static void turn(float a, float o[16])
{
	float ca = cosf(a), sa = sinf(a), cb = cosf(0.6f), sb = sinf(0.6f), r[3][3] = { { ca, 0, sa }, { sb * sa, cb, -sb * ca }, { -cb * sa, sb, cb * ca } }, f = 2.1f, n = 1, z = 10;
	for (int c = 0; c < 3; c++) { float x = r[0][c], y = r[1][c], d = r[2][c]; o[4 * c] = f * x; o[4 * c + 1] = -f * y; o[4 * c + 2] = -d * z / (z - n); o[4 * c + 3] = -d; }
	o[12] = o[13] = 0; o[14] = 5 * z / (z - n) - n * z / (z - n); o[15] = 5;
}
static int frame(float a)
{
	float m[16]; VkClearValue cl = { .color.float32 = { 0.063f, 0.094f, 0.125f, 1 } }; VkCommandBufferBeginInfo b = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT }; VkRenderPassBeginInfo r = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = Rp, .framebuffer = Fb, .renderArea = { { 0, 0 }, { SIDE, SIDE } }, .clearValueCount = 1, .pClearValues = &cl };
	turn(a, m); OK(BeginCommandBuffer(Cb, &b)); CmdBeginRenderPass(Cb, &r, VK_SUBPASS_CONTENTS_INLINE); CmdBindPipeline(Cb, VK_PIPELINE_BIND_POINT_GRAPHICS, Pipe); CmdPushConstants(Cb, Pl, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, m); CmdDraw(Cb, 36, 1, 0, 0); CmdEndRenderPass(Cb);
	VkBufferImageCopy c = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { SIDE, SIDE, 1 } }; CmdCopyImageToBuffer(Cb, Img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, Buf, 1, &c);
	VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT }; CmdPipelineBarrier(Cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
	OK(EndCommandBuffer(Cb)); VkSubmitInfo s = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &Cb }; OK(QueueSubmit(Q, 1, &s, Fence)); OK(WaitForFences(D, 1, &Fence, 1, 10000000000ull)); OK(ResetFences(D, 1, &Fence)); return 0;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) { if (m == WM_DESTROY) { PostQuitMessage(0); return 0; } return DefWindowProcA(w, m, a, b); }
int main(int c, char **v)
{
	int null = getenv("AHLOGPU_NULL") != NULL, test = c > 1 && !strcmp(v[1], "test"), e; double t, gpu = 0, last; int n = 0;
	Out = fopen("gpudemo.txt", "w"); SetProcessDPIAware(); SetUnhandledExceptionFilter(crash); SetErrorMode(SEM_NOGPFAULTERRORBOX);
	if (!null && !getenv("GPUDEMO_PC") && raw()) return 1;
	if (setup()) { say("VULKAN: DID NOT START\n"); return 2; }
	say("first frame...\n"); if (frame(0.7f)) return 3;
	memcpy(Shot, Pix, sizeof Shot); bmp("cube.bmp", Shot, SIDE, SIDE);
	uint32_t corner = Shot[5 * SIDE + 5] & 0xFFFFFF, in = 0; for (int i = 0; i < SIDE * SIDE; i++) in += (Shot[i] & 0xFFFFFF) != corner;
	say("corner %06x, %u cube pixels\n", corner, in); e = null ? 0 : corner != 0x101820 || in < 20000 || in > 200000;
	t = ms(); for (int i = 0; i < 500; i++) if (frame(i * 0.02f)) return 3; t = ms() - t; say("500 frames in %.0f ms = %.0f per second\n", t, 500000 / t);
	say(null ? "dry run, nothing was drawn\n" : e ? "VULKAN: THE PICTURE IS WRONG, see cube.bmp\n" : "VULKAN: THE CUBE WORKS\n"); if (test) return e;
	WNDCLASSA wc = { .lpfnWndProc = proc, .hInstance = GetModuleHandle(NULL), .lpszClassName = "cube", .hCursor = LoadCursor(NULL, IDC_ARROW) }; RegisterClassA(&wc); RECT q = { 0, 0, 2 * SIDE - 100, 2 * SIDE - 100 }; AdjustWindowRect(&q, WS_OVERLAPPEDWINDOW, 0);
	HWND w = CreateWindowA("cube", "Ahlo 1 GPU", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 80, q.right - q.left, q.bottom - q.top, NULL, NULL, wc.hInstance, NULL); BITMAPINFO bi = { { 40, SIDE, -SIDE, 1, 32 } }; last = ms();
	for (MSG m;;) { while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) { DeviceWaitIdle(D); return 0; } TranslateMessage(&m); DispatchMessageA(&m); }
		double a = ms(); if (frame((float)fmod(a / 1200, 6.2831853))) return 3; gpu += ms() - a; memcpy(Shot, Pix, sizeof Shot); RECT z; GetClientRect(w, &z); HDC d = GetDC(w); SetStretchBltMode(d, COLORONCOLOR); StretchDIBits(d, 0, 0, z.right, z.bottom, 0, 0, SIDE, SIDE, Shot, &bi, DIB_RGB_COLORS, SRCCOPY); ReleaseDC(w, d);
		if (++n, ms() - last > 1000) { char s[99]; double f = n * 1000 / (ms() - last); sprintf(s, "Ahlo 1 GPU: %.0f fps, GPU part %.1f ms", f, gpu / n); SetWindowTextA(w, s); say("%s\n", s); n = 0; gpu = 0; last = ms(); } }
}
