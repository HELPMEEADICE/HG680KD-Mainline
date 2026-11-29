@echo -off
if exist \EFI\Linux\Image.efi then
  if exist \EFI\Linux\hi3798mv320-fiberhome-hg680kd-arm64.dtb then
    \EFI\Linux\Image.efi dtb=\EFI\Linux\hi3798mv320-fiberhome-hg680kd-arm64.dtb acpi=off console=tty0 console=ttyAMA0,115200n8 earlycon=pl011,mmio32,0xf8b00000 clk_ignore_unused cma=384M ro
  endif
endif
