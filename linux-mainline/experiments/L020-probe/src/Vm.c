// QEMU-only entry adapter. Load the same kernel and initrd, with a virt DTB.
#include <Uefi.h>
#include <Protocol/DevicePath.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
STATIC VOID CopyMem(VOID *D, CONST VOID *S, UINTN N) {
  UINT8 *d=D; CONST UINT8 *s=S; while (N--) *d++=*s++;
}
STATIC VOID Mark(UINTN Stage, UINT64 Value) {
  // PL011 on QEMU virt only
  *(volatile UINT32 *)0x9000000='0'+Stage;
}
#include "Launch.c"
STATIC EFI_GUID FileGuid=EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
EFI_STATUS EFIAPI VmMain(EFI_HANDLE Self, EFI_SYSTEM_TABLE *St) {
  EFI_BOOT_SERVICES *B=St->BootServices;
  EFI_LOADED_IMAGE_PROTOCOL *L;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Root,*File;
  VOID *Data[3];
  UINTN N[3]={9000000,2000000,17000000};
  CHAR16 *Names[]={L"\\EFI\\UniXNU\\Image",L"\\EFI\\UniXNU\\msm8996-gree-g0345d.dtb",L"\\EFI\\UniXNU\\debian-initrd.cpio.xz"};
  if (EFI_ERROR(B->HandleProtocol(Self,&LoadedGuid,(VOID **)&L)) ||
      EFI_ERROR(B->HandleProtocol(L->DeviceHandle,&FileGuid,(VOID **)&Fs)) ||
      EFI_ERROR(Fs->OpenVolume(Fs,&Root))) return EFI_NOT_FOUND;
  for (UINTN i=0;i<3;i++) {
    if (EFI_ERROR(Root->Open(Root,&File,Names[i],EFI_FILE_MODE_READ,0)) ||
        EFI_ERROR(B->AllocatePool(EfiLoaderData,N[i],&Data[i])) ||
        EFI_ERROR(File->Read(File,&N[i],Data[i]))) return EFI_LOAD_ERROR;
    File->Close(File);
  }
  Root->Close(Root);
  return Launch(B,Self,Data[0],N[0],Data[1],N[1],Data[2],N[2]);
}
