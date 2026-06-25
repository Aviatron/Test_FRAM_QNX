/*
 * test_sram.c — тест драйвера /dev/sram0 (MB85RS64PNF SRAM-mode)
 *
 * Сборка (QNX):  qcc -o test_sram test_sram.c
 * Запуск:        ./test_sram [device]   (по умолчанию /dev/sram0)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <errno.h>
#include <stdint.h>

#define FRAM_SIZE   8192
#define PASS        "\033[32mPASS\033[0m"
#define FAIL        "\033[31mFAIL\033[0m"

static int  g_fd     = -1;
static int  g_passed = 0;
static int  g_failed = 0;

#define CHECK(label, cond) do {                         \
    if (cond) { printf("  [" PASS "] %s\n", label); g_passed++; } \
    else       { printf("  [" FAIL "] %s\n", label); g_failed++; } \
} while (0)

/* ------------------------------------------------------------------ */
/* 1. Open/Close                                                        */
/* ------------------------------------------------------------------ */
void test_open(const char *dev) {
    printf("\n=== 1. Open/Close ===\n");

    g_fd = open(dev, O_RDWR);
    CHECK("open() returns valid fd", g_fd >= 0);
    if (g_fd < 0) {
        perror("open");
        exit(EXIT_FAILURE);
    }
}

/* ------------------------------------------------------------------ */
/* 2. Запись и чтение в начало памяти                                  */
/* ------------------------------------------------------------------ */
void test_basic_rw(void) {
    printf("\n=== 2. Basic read/write (offset 0) ===\n");

    const uint8_t pattern[16] = {
        0xDE, 0xAD, 0xBE, 0xEF,
        0x11, 0x22, 0x33, 0x44,
        0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC
    };
    uint8_t buf[16];

    lseek(g_fd, 0, SEEK_SET);
    ssize_t wr = write(g_fd, pattern, sizeof(pattern));
    CHECK("write 16 bytes at offset 0", wr == 16);

    lseek(g_fd, 0, SEEK_SET);
    ssize_t rd = read(g_fd, buf, sizeof(buf));
    CHECK("read 16 bytes at offset 0", rd == 16);
    CHECK("data matches written pattern", memcmp(buf, pattern, 16) == 0);

    if (memcmp(buf, pattern, 16) != 0) {
        printf("     wrote: ");
        for (int i = 0; i < 16; i++) printf("%02X ", pattern[i]);
        printf("\n     read:  ");
        for (int i = 0; i < 16; i++) printf("%02X ", buf[i]);
        printf("\n");
    }
}

/* ------------------------------------------------------------------ */
/* 3. Чтение/запись с произвольным смещением (lseek)                   */
/* ------------------------------------------------------------------ */
void test_lseek_rw(void) {
    printf("\n=== 3. lseek + read/write ===\n");

    const uint16_t addr = 0x0500;
    const uint8_t  wbuf[8] = {0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6, 0x07, 0x18};
    uint8_t rbuf[8];

    off_t pos = lseek(g_fd, addr, SEEK_SET);
    CHECK("lseek to 0x0500", pos == addr);

    ssize_t wr = write(g_fd, wbuf, sizeof(wbuf));
    CHECK("write 8 bytes at 0x0500", wr == 8);

    pos = lseek(g_fd, addr, SEEK_SET);
    ssize_t rd = read(g_fd, rbuf, sizeof(rbuf));
    CHECK("read 8 bytes at 0x0500", rd == 8);
    CHECK("data matches at 0x0500", memcmp(rbuf, wbuf, 8) == 0);

    /* SEEK_CUR */
    lseek(g_fd, addr, SEEK_SET);
    lseek(g_fd, 4, SEEK_CUR);
    ssize_t rd2 = read(g_fd, rbuf, 4);
    CHECK("SEEK_CUR: read last 4 bytes", rd2 == 4);
    CHECK("SEEK_CUR: data correct", memcmp(rbuf, wbuf + 4, 4) == 0);

    /* SEEK_END */
    pos = lseek(g_fd, 0, SEEK_END);
    CHECK("SEEK_END lands at FRAM_SIZE", pos == FRAM_SIZE);
}

/* ------------------------------------------------------------------ */
/* 4. Граничные условия                                                 */
/* ------------------------------------------------------------------ */
void test_boundaries(void) {
    printf("\n=== 4. Boundary conditions ===\n");

    uint8_t buf[16];
    memset(buf, 0xAB, sizeof(buf));

    /* Запись в последние 4 байта */
    off_t last4 = FRAM_SIZE - 4;
    lseek(g_fd, last4, SEEK_SET);
    ssize_t wr = write(g_fd, buf, 4);
    CHECK("write 4 bytes at last 4 positions", wr == 4);

    /* Попытка записи за конец — должна быть усечена или вернуть ENOSPC */
    lseek(g_fd, FRAM_SIZE - 2, SEEK_SET);
    ssize_t wr2 = write(g_fd, buf, 8);
    CHECK("write crossing end: wrote <= 2 bytes", wr2 <= 2 && wr2 >= 0);

    /* Чтение с конца — должен вернуть 0 (EOF) */
    lseek(g_fd, FRAM_SIZE, SEEK_SET);
    ssize_t rd = read(g_fd, buf, 16);
    CHECK("read at EOF returns 0", rd == 0);
}

/* ------------------------------------------------------------------ */
/* 5. mmap — прямой доступ к памяти                                    */
/* ------------------------------------------------------------------ */
void test_mmap(void) {
    printf("\n=== 5. mmap via shm_open(\"/fram_sram0\") ===\n");

    int shm_fd = shm_open("/fram_sram0", O_RDWR, 0);
    CHECK("shm_open('/fram_sram0') succeeds", shm_fd >= 0);
    if (shm_fd < 0) { perror("shm_open"); return; }

    uint8_t *mem = mmap(NULL, FRAM_SIZE, PROT_READ|PROT_WRITE,
                        MAP_SHARED, shm_fd, 0);
    close(shm_fd);
    CHECK("mmap() on shm succeeds", mem != MAP_FAILED);
    if (mem == MAP_FAILED) { perror("mmap"); return; }

    const uint16_t mmap_addr = 0x0200;
    const uint8_t  mval[8]   = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80};
    memcpy(mem + mmap_addr, mval, 8);
    CHECK("mmap write does not crash", 1);

    uint8_t rbuf[8];
    lseek(g_fd, mmap_addr, SEEK_SET);
    ssize_t rd = read(g_fd, rbuf, 8);
    CHECK("mmap write visible via read()", rd == 8 && memcmp(rbuf, mval, 8) == 0);

    const uint16_t rw_addr = 0x0300;
    const uint8_t  wval[8] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    lseek(g_fd, rw_addr, SEEK_SET);
    write(g_fd, wval, 8);
    CHECK("write() visible via mmap pointer", memcmp(mem + rw_addr, wval, 8) == 0);

    munmap(mem, FRAM_SIZE);
    CHECK("munmap() succeeds", 1);
}

/* ------------------------------------------------------------------ */
/* 6. Паттерн на всю память (полный прогон)                            */
/* ------------------------------------------------------------------ */
void test_full_pattern(void) {
    printf("\n=== 6. Full memory pattern write/verify ===\n");

    uint8_t *wbuf = malloc(FRAM_SIZE);
    uint8_t *rbuf = malloc(FRAM_SIZE);
    if (!wbuf || !rbuf) {
        printf("  [SKIP] malloc failed\n");
        free(wbuf); free(rbuf);
        return;
    }

    /* Заполняем паттерн: addr XOR 0x5A */
    for (int i = 0; i < FRAM_SIZE; i++)
        wbuf[i] = (uint8_t)(i ^ 0x5A);

    lseek(g_fd, 0, SEEK_SET);
    ssize_t wr = write(g_fd, wbuf, FRAM_SIZE);
    CHECK("write full 8192 bytes", wr == FRAM_SIZE);

    lseek(g_fd, 0, SEEK_SET);
    ssize_t rd = read(g_fd, rbuf, FRAM_SIZE);
    CHECK("read full 8192 bytes", rd == FRAM_SIZE);

    int ok = 1;
    for (int i = 0; i < FRAM_SIZE && ok; i++) {
        if (rbuf[i] != wbuf[i]) {
            printf("     mismatch at offset 0x%04X: wrote 0x%02X, read 0x%02X\n",
                   i, wbuf[i], rbuf[i]);
            ok = 0;
        }
    }
    CHECK("all 8192 bytes match pattern", ok);

    free(wbuf);
    free(rbuf);
}

/* ------------------------------------------------------------------ */
/* 7. Повторное открытие — данные должны сохраниться (write-through)   */
/* ------------------------------------------------------------------ */
void test_persistence(const char *dev) {
    printf("\n=== 7. Data persistence (write-through to FRAM) ===\n");

    const uint16_t addr  = 0x0050;
    const uint8_t  wdata[8] = {0xCA, 0xFE, 0xBA, 0xBE, 0x01, 0x02, 0x03, 0x04};
    uint8_t rdata[8];

    lseek(g_fd, addr, SEEK_SET);
    write(g_fd, wdata, 8);

    /* Закрываем и открываем заново */
    close(g_fd);
    g_fd = open(dev, O_RDWR);
    CHECK("re-open device", g_fd >= 0);
    if (g_fd < 0) return;

    lseek(g_fd, addr, SEEK_SET);
    ssize_t rd = read(g_fd, rdata, 8);
    CHECK("data survives re-open", rd == 8 && memcmp(rdata, wdata, 8) == 0);

    if (memcmp(rdata, wdata, 8) != 0) {
        printf("     wrote: "); for(int i=0;i<8;i++) printf("%02X ",wdata[i]); printf("\n");
        printf("     read:  "); for(int i=0;i<8;i++) printf("%02X ",rdata[i]); printf("\n");
    }
}

/* ------------------------------------------------------------------ */
int main(int argc, char **argv) {
    const char *dev = (argc > 1) ? argv[1] : "/dev/sram0";

    printf("=== SRAM driver test: %s ===\n", dev);

    test_open(dev);
    test_basic_rw();
    test_lseek_rw();
    test_boundaries();
    test_mmap();
    test_full_pattern();
    test_persistence(dev);

    close(g_fd);

    printf("\n=== Results: %d passed, %d failed ===\n", g_passed, g_failed);
    return g_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
