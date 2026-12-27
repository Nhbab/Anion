#include "efos.h"

int main(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "/tmp/hello.txt";
    const char *msg  = (argc >= 3) ? argv[2] : "Written from Ring 3 .ef program!\n";

    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC);
    if (fd < 0) {
        printf("writefile: failed to open '%s'\n", path);
        return 1;
    }
    write(fd, msg, strlen(msg));
    if (msg[strlen(msg) - 1] != '\n')
        write(fd, "\n", 1);
    close(fd);

    printf("writefile: wrote '%s', reading back:\n", path);
    fd = open(path, O_RDONLY);
    char buf[128];
    int n = read(fd, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        printf("  %s", buf);
    }
    close(fd);
    return 0;
}
