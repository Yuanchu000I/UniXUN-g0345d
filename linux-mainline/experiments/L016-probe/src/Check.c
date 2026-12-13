// SPDX-License-Identifier: BSD-2-Clause
// Built into PlatformBm.c. L006 glyphs and text() are prepended by build-l007.sh.
#include <Protocol/SimpleFileSystem.h>

STATIC VOID *KernelData, *TreeData, *InitrdData;
STATIC VOID Mark(UINTN Stage, UINT64 Value)
{
  text(7,"                                                            ",0,0,0);
  text(7," L016 STAGE ",Stage,2,0);
  text(7,"VALUE ",Value,16,17);
  if (Stage==1) text(7,"PREPARE",0,0,41);
  if (Stage==2) text(7,"LOAD IMAGE",0,0,41);
  if (Stage==3) text(7,"START IMAGE",0,0,41);
  if (Stage==4) text(7,"INITRD COPY",0,0,41);
  if (Stage==5) text(7,"EBS EVENT",0,0,41);
  if (Stage==6) text(7,"RETURN STOP",0,0,41);
  __asm__ volatile("dsb sy" ::: "memory");
}
// L016_LAUNCH
STATIC UINT32
FileCrc(EFI_FILE_PROTOCOL *Root, CHAR16 *Path, UINTN Size, VOID **Keep)
{
  EFI_FILE_PROTOCOL *File;
  UINT32 Crc = 0;
  UINTN N = Size + 1;
  VOID *Data;
  if (!Root || EFI_ERROR(Root->Open(Root, &File, Path, EFI_FILE_MODE_READ, 0))) return 0;
  Data = AllocatePool(N);
  if (Data) {
    if (!EFI_ERROR(File->Read(File, &N, Data)) && N == Size &&
        EFI_ERROR(gBS->CalculateCrc32(Data, N, &Crc))) Crc = 0;
    if (Keep && Crc) *Keep=Data; else FreePool(Data);
  }
  File->Close(File);
  return Crc;
}

STATIC UINT64 MapStorage[8192];

STATIC UINT32
CheckMap(UINT64 Disk, UINTN *Count, UINT64 *FreePages)
{
  UINTN Size = sizeof(MapStorage), Key, Step, I;
  UINT32 Version, Flags = 0;
  UINT64 FdBytes = 0, DiskBytes = 0, Prev = 0;
  if (EFI_ERROR(gBS->GetMemoryMap(&Size, (EFI_MEMORY_DESCRIPTOR *)MapStorage,
      &Key, &Step, &Version)) || Step < sizeof(EFI_MEMORY_DESCRIPTOR) ||
      (Step & 7) || !Size || Size > sizeof(MapStorage) || Size % Step) return 1;
  *Count = Size / Step;
  for (I = 0; I < Size; I += Step) {
    EFI_MEMORY_DESCRIPTOR *D = (VOID *)((UINT8 *)MapStorage + I);
    UINT64 A = D->PhysicalStart, B = A + (D->NumberOfPages << 12);
    if (B <= A || (A & 4095) || D->NumberOfPages > (MAX_UINT64 >> 12)) return 1;
    if (D->Type == EfiReservedMemoryType || D->Type == EfiMemoryMappedIO ||
        D->Type == EfiMemoryMappedIOPortSpace || D->Type == EfiUnusableMemory) continue;
    if (A < Prev) Flags |= 2;
    Prev = B;
    if (A < 0x80000000 || B > 0x178c00000ULL) Flags |= 4;
    if (A < 0x91800000 && B > 0x83400000) Flags |= 8;
    if (A < 0xb4000000 && B > 0xb1c00000) Flags |= 16;
    if (D->Type == EfiConventionalMemory) {
      *FreePages += D->NumberOfPages;
      if (A < 0x80800000 || (A < 0x83400000 && B > 0x82000000)) Flags |= 32;
    }
    if (D->Type != EfiBootServicesData) continue;
    if (A < 0x91e00000 && B > 0x91800000)
      FdBytes += MIN(B,0x91e00000ULL) - MAX(A,0x91800000ULL);
    if (A < Disk + 0x1800000 && B > Disk)
      DiskBytes += MIN(B,Disk+0x1800000) - MAX(A,Disk);
  }
  if (FdBytes != 0x600000) Flags |= 64;
  if (!Disk || DiskBytes != 0x1800000) Flags |= 128;
  if (!*FreePages) Flags |= 256;
  return Flags;
}

STATIC __attribute__((noinline,used)) VOID
L016Check(VOID)
{
  volatile UINT64 *Slot = (volatile UINT64 *)(UINTN)0x91801000;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Root = NULL;
  UINT64 Disk = Slot[2], FreePages = 0;
  UINTN Count = 0;
  UINT32 Image, Dtb, Initrd, Menu, Flags, Crc = 0;
  BOOLEAN Good;
  UINTN Row;
  for (Row=0; Row<8; Row++)
    text(Row,"                                                            ",0,0,0);
  text(0," L016 UEFI   BDS   RAM ONLY",0,0,0);
  text(1," FDT ",Slot[0],8,0);
  text(1,"TAIL ",Slot[1],8,16);
  text(1,"FD ",0x91800000,8,33);
  text(2," DISK ",Disk,16,0);
  if (Slot[3] && !EFI_ERROR(gBS->HandleProtocol((EFI_HANDLE)(UINTN)Slot[3],
      &gEfiSimpleFileSystemProtocolGuid,(VOID **)&Fs))) {
    if (EFI_ERROR(Fs->OpenVolume(Fs,&Root))) Root = NULL;
  }
  text(2,Root ? "FS OPEN" : "FS FAIL",0,0,26);
  Image = FileCrc(Root,L"\\EFI\\UniXNU\\Image",7852544,&KernelData);
  text(3," IMAGE ",Image,8,0);
  Dtb = FileCrc(Root,L"\\EFI\\UniXNU\\msm8996-gree-g0345d.dtb",59236,&TreeData);
  text(3,"DTB ",Dtb,8,19);
  Initrd = FileCrc(Root,L"\\EFI\\UniXNU\\debian-initrd.cpio.xz",16758012,&InitrdData);
  text(4," INITRD ",Initrd,8,0);
  Menu = FileCrc(Root,L"\\EFI\\UniXNU\\unixnu.toml",493,NULL);
  text(4,"MENU ",Menu,8,19);
  if (Root) Root->Close(Root);
  Flags = CheckMap(Disk,&Count,&FreePages);
  if (!Flags && EFI_ERROR(gBS->CalculateCrc32((VOID *)(UINTN)Disk,0x1800000,&Crc))) Crc=0;
  text(5," MAP ",Count,4,0);
  text(5,"FREE PAGES ",FreePages,8,12);
  text(5,"FLAGS ",Flags,4,34);
  text(6," FAT ",Crc,8,0);
  Good = !Flags && Crc==0x889ae4fb && Image==0xbaa62926 && Dtb==0x194204f9 &&
         Initrd==0x7f793026 && Menu==0x11f1ca79 && Slot[0]==0x82000000 &&
         Slot[1]==0x80080000 && Disk!=0xa0000000;
  if (Good && KernelData && TreeData && InitrdData) {
    EFI_STATUS Returned = Launch(gBS,gImageHandle,KernelData,7852544,TreeData,59236,InitrdData,16758012);
    Mark(6,Returned);
  } else {
    text(7," L016 CHECK   STOP",0,0,0);
  }
  __asm__ volatile("dsb sy" ::: "memory");
  for (;;) __asm__ volatile("wfe");
}
