#include "vf_pcie_uapi.h"
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void) {
  int fd = open("/dev/vf_pcie0", O_RDWR);
  if (fd < 0) {
    perror("open");
    return 1;
  }

  printf("Device opened. Unbind PCI driver now.\n");
  fflush(stdout);

  sleep(10);

  struct vf_ioctl_submit req = {
      .device_offset = 0,
      .length = 64,
      .pattern = 0xAB,
  };

  if (ioctl(fd, VF_IOCTL_SUBMIT, &req) < 0)
    perror("ioctl after unbind");
  else
    printf("Unexpected success\n");

  close(fd);
  return 0;
}
