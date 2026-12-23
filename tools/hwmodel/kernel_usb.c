/* What only the USB driver needs of the kernel. dmar.c is tested here as well, because no virtual machine starts that way. */
#include "kernel.h"
#include <usb.h>
#include <ipc.h>

static struct { void (*key)(int code, int down); void (*mouse)(const struct mouse_event *e); } input;
API int shim_keyboards, shim_mice;
API void shim_extra(void *callbacks) { memcpy(&input, callbacks, sizeof input); }

static struct pci_dev card = {.cls = 0x0C, .sub = 3, .prog = 0x30};
struct pci_dev *pci_devs = &card;
u64 pci_bar(struct pci_dev *d, int i, u64 *size) { if (size) model.wrong("the size of the registers is asked for while the firmware uses them"); return i ? 0 : 0x6001120000ull; }
void pci_enable(struct pci_dev *d) { (void)d; }
int pci_msi(struct pci_dev *d, irq_fn fn, void *arg, const char *name) { if (!shim_msi) return -1; handler = fn; handler_arg = arg; return 0x40; }
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) { return (void *)(pa >> 32 ? REGS : REGS + pa); }
static struct acpi_sdt *dmar;
struct acpi_sdt *acpi_find(const char *sig) { return memcmp(sig, "DMAR", 4) ? NULL : dmar; }
API void shim_remapping(void *table) { dmar = table; iommu_off(); }

static bool caps;
void input_key_held(int code, bool down) { if (code == KEY_CAPS && down) caps = !caps; input.key(code, down); }
void input_mouse(const struct mouse_event *e) { input.mouse(e); }
bool input_caps(void) { return caps; }
void input_present(int k, int m) { shim_keyboards += k; shim_mice += m; }

API void shim_run(void) { xhci_init(); drive(); }
API void shim_stop(void) { usb_stop(); }
