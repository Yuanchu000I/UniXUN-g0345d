// SPDX-License-Identifier: BSD-2-Clause
// Inputs remain allocated through StartImage. On any return the caller
// parks this one-shot RAM diagnostic, never resumes firmware boot selection.
#include <Protocol/LoadFile2.h>
#include <Guid/LinuxEfiInitrdMedia.h>

STATIC EFI_GUID TreeGuid = {0xb1b621d5,0xf19c,0x41a5,{0x83,0x0b,0xd9,0x15,0x2c,0x69,0xaa,0xe0}};
STATIC EFI_GUID PathGuid = EFI_DEVICE_PATH_PROTOCOL_GUID;
STATIC EFI_GUID MediaGuid = EFI_LOAD_FILE2_PROTOCOL_GUID;
STATIC EFI_GUID LoadedGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
STATIC CHAR16 Options[] = L"console=tty0 rdinit=/init loglevel=8 ignore_loglevel fbcon=font:VGA8x16 vt.global_cursor_default=0 maxcpus=1 clk_ignore_unused efi=noruntime panic=0 oops=panic panic_sys_info=all_bt pd_ignore_unused regulator_ignore_unused";
STATIC struct {
  VENDOR_DEVICE_PATH Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} MediaPath = {
  {{MEDIA_DEVICE_PATH,MEDIA_VENDOR_DP,{sizeof(VENDOR_DEVICE_PATH),0}},LINUX_EFI_INITRD_MEDIA_GUID},
  {END_DEVICE_PATH_TYPE,END_ENTIRE_DEVICE_PATH_SUBTYPE,{4,0}}
};
STATIC VOID *RamData;
STATIC UINTN RamBytes;

STATIC EFI_STATUS EFIAPI
ReadInitrd(EFI_LOAD_FILE2_PROTOCOL *This, EFI_DEVICE_PATH_PROTOCOL *Path,
           BOOLEAN Policy, UINTN *Size, VOID *Buffer)
{
  if (Policy) return EFI_UNSUPPORTED;
  if (!Size || !Path) return EFI_INVALID_PARAMETER;
  if (Path->Type!=END_DEVICE_PATH_TYPE || Path->SubType!=END_ENTIRE_DEVICE_PATH_SUBTYPE ||
      Path->Length[0]!=4 || Path->Length[1]) return EFI_NOT_FOUND;
  if (!Buffer || *Size<RamBytes) {
    *Size=RamBytes;
    return EFI_BUFFER_TOO_SMALL;
  }
  CopyMem(Buffer,RamData,RamBytes);
  *Size=RamBytes;
  Mark(4, RamBytes);
  return EFI_SUCCESS;
}
STATIC EFI_LOAD_FILE2_PROTOCOL Media = {ReadInitrd};

STATIC VOID EFIAPI Leaving(EFI_EVENT Event, VOID *Context)
{
  // No allocation or Boot Services calls during ExitBootServices notification.
  Mark(5,0);
}

STATIC __attribute__((noinline,used)) EFI_STATUS
Launch(EFI_BOOT_SERVICES *Bs, EFI_HANDLE Parent, VOID *Kernel, UINTN KernelSize,
       VOID *Tree, UINTN TreeSize, VOID *Initrd, UINTN InitrdSize)
{
  EFI_HANDLE Image=NULL, Handle=NULL;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_PHYSICAL_ADDRESS Fdt=0;
  EFI_EVENT ExitEvent;
  EFI_STATUS S;
  Mark(1,KernelSize);
  S=Bs->AllocatePages(AllocateAnyPages,EfiACPIReclaimMemory,EFI_SIZE_TO_PAGES(TreeSize),&Fdt);
  if (EFI_ERROR(S)) return S;
  CopyMem((VOID *)(UINTN)Fdt,Tree,TreeSize);
  S=Bs->InstallConfigurationTable(&TreeGuid,(VOID *)(UINTN)Fdt);
  if (EFI_ERROR(S)) return S;
  RamData=Initrd;
  RamBytes=InitrdSize;
  S=Bs->InstallMultipleProtocolInterfaces(&Handle,&PathGuid,&MediaPath,&MediaGuid,&Media,NULL);
  if (EFI_ERROR(S)) return S;
  Mark(2,Fdt);
  S=Bs->LoadImage(FALSE,Parent,NULL,Kernel,KernelSize,&Image);
  if (EFI_ERROR(S)) return S;
  S=Bs->HandleProtocol(Image,&LoadedGuid,(VOID **)&Loaded);
  if (EFI_ERROR(S)) return S;
  Loaded->LoadOptions=Options;
  Loaded->LoadOptionsSize=sizeof(Options);
  S=Bs->CreateEvent(EVT_SIGNAL_EXIT_BOOT_SERVICES,TPL_NOTIFY,Leaving,NULL,&ExitEvent);
  if (EFI_ERROR(S)) return S;
  Mark(3,(UINTN)Loaded->ImageBase);
  return Bs->StartImage(Image,NULL,NULL);
}
