#include "sbtest.h"

#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

/* Ri đại điện cho dòng i trong bảng hành vi bắt buộc */

/* Test 01 - Kiểm tra 2 node device có tồn tại và có số major và minor đúng */
int t01(void)
{
	struct stat a, b; /* struct stat chứa thông tin về file */

	CHECK(stat(DEV0, &a) == 0 && S_ISCHR(a.st_mode), DEV0 " missing");		/* S_ISCHR(mode) trả về 1 nếu file là character driver */
	CHECK(stat(DEV1, &b) == 0 && S_ISCHR(b.st_mode), DEV1 " missing");
	CHECK(major(a.st_rdev) == major(b.st_rdev), "different major numbers");
	CHECK(minor(a.st_rdev) != minor(b.st_rdev), "same minor number");
	return 0;
}

/* Test 02 - Kiểm tra 2 thiết bị không chung buffer, viết vào sbpipe0 và kiểm tra sbpipe1 có trống hay không */
int t02(void)
{
	int w0 = open_dev(DEV0, O_WRONLY);
	int w1 = open_dev(DEV1, O_WRONLY);
	int r1 = open_dev(DEV1, O_RDONLY | O_NONBLOCK);
	char c;

	CHECK(write(w0, "x", 1) == 1, "write to sbpipe0 failed");
	CHECK(read(r1, &c, 1) == -1 && errno == EAGAIN, "data written to sbpipe0 appeared in sbpipe1");
	close(w1);
	return 0;
}

/* Test 03 - Kiểm tra kích thước buffer */
int t03(void)
{
	int w = open_dev(DEV0, O_WRONLY | O_NONBLOCK), n = 0;

	while (n < 1000 && write(w, "x", 1) == 1)
		n++;
	printf("  buffer accepted %d bytes\n", n);	
	CHECK(n == 128, "expected exactly 128 bytes");
	return 0;
}

/* Test 04 - Kiểm tra lseek có bị cấm hay không */
int t04(void)
{
	int fd = open_dev(DEV0, O_RDONLY);

	CHECK(lseek(fd, 0, SEEK_SET) == -1 && errno == ESPIPE, "lseek did not fail with ESPIPE");
	return 0;
}

/* Test 05 (R1) - Kiểm tra mỗi byte ghi có được đọc đúng một lần hay không */
int t05(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY | O_NONBLOCK);
	char buf[16];

	CHECK(write(w, "abcdef", 6) == 6, "write failed");
	CHECK(read(r, buf, 4) == 4 && memcmp(buf, "abcd", 4) == 0, "first read is not \"abcd\"");
	CHECK(read(r, buf, 16) == 2 && memcmp(buf, "ef", 2) == 0, "second read is not \"ef\"");
	CHECK(read(r, buf, 16) == -1 && errno == EAGAIN, "bytes were not removed");
	return 0;
}

/* Test 06 (R2) - Buffer rỗng, vẫn còn tiến trình ghi đang mở thiết bị. Ngủ đến khi có dữ liệu */
int t06(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY);
	struct bg reader;

	bg_start(&reader, r, 0, 64);
	msleep(300);
	CHECK(!reader.done, "read returned instead of sleeping");
	CHECK(write(w, "hi", 2) == 2, "write failed");
	CHECK(bg_returned_within(&reader, 1000), "reader was not woken up by the write");
	CHECK(reader.ret == 2, "reader got %zd bytes, expected 2", reader.ret);
	return 0;
}

/* Test 07 (R3) - Buffer rỗng, không còn tiến trình ghi nào mở thì trả về 0 */
int t07(void)
{
	int w = open_dev(DEV0, O_WRONLY);
	int r;
	char buf[16];

	close(w);
	r = open_dev(DEV0, O_RDONLY);
	CHECK(read(r, buf, 16) == 0, "read did not return 0");
	return 0;
}

/* Test 08 (R4) - Lưu nhiều byte nhất có thể và trả về số byte đã lưu */
int t08(void)
{
	int w = open_dev(DEV0, O_WRONLY);
	char big[100];

	memset(big, 'b', sizeof(big));
	CHECK(fill(w, CAP - 10) == 0, "fill failed");
	ssize_t n = write(w, big, 100);
	CHECK(n == 10, "write returned %zd, expected 10", n);
	return 0;
}

/* Test 09 (R5) - Ngủ khi tiến trình đọc giải phóng chỗ */
int t09(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY);
	struct bg writer;
	char buf[100];

	CHECK(fill(w, CAP) == 0, "fill failed");
	memset(writer.buf, 'w', 10);
	bg_start(&writer, w, 1, 10);
	msleep(300);
	CHECK(!writer.done, "write returned instead of sleeping");
	CHECK(read(r, buf, 100) == 100, "read failed");
	CHECK(bg_returned_within(&writer, 1000), "writer was not woken up by the read");
	CHECK(writer.ret == 10, "writer stored %zd bytes, expected 10", writer.ret);
	return 0;
}

/* Test 10 (R6) - Lưu tối đa 64 byte và lưu 1 lần, không xen kẽ */
int t10(void)
{
	int w = open_dev(DEV0, O_WRONLY), wnb = open_dev(DEV0, O_WRONLY | O_NONBLOCK);
	char msg[64];

	memset(msg, 'm', sizeof(msg));
	CHECK(fill(w, CAP - 40) == 0, "fill failed");
	ssize_t n = write(wnb, msg, 64);
	CHECK(n == -1 && errno == EAGAIN, "64-byte write was split: %zd bytes stored", n);
	return 0;
}

/* Test 11 (R7) - Với cờ O_NONBLOCK: trả EAGAIN thay vì ngủ */
int t11(void)
{
	int w = open_dev(DEV0, O_WRONLY);
	int rnb = open_dev(DEV0, O_RDONLY | O_NONBLOCK);
	int wnb = open_dev(DEV0, O_WRONLY | O_NONBLOCK);
	char c;

	CHECK(read(rnb, &c, 1) == -1 && errno == EAGAIN, "read on empty buffer did not give EAGAIN");
	CHECK(fill(w, CAP) == 0, "fill failed");
	CHECK(write(wnb, "x", 1) == -1 && errno == EAGAIN, "write on full buffer did not give EAGAIN");
	return 0;
}

static void on_signal(int sig) { (void)sig; } /* Hàm xử lý ngắt */

/* Test 12 (R8) - Đang ngủ thì nhận tín hiệu (signal), trả về ERESTARTSYS */
int t12(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY);
	struct sigaction sa = { .sa_handler = on_signal };   /* Ta dùng struct sigaction để cho kernel biết hàm xử lý khi tín hiệu ngắt đến */
	struct bg reader;

	sigaction(SIGUSR1, &sa, NULL); /* Dùng struct sa để cài đặt cho tín hiệu SIGUSR1 */
	bg_start(&reader, r, 0, 64);
	msleep(300);
	CHECK(!reader.done, "read did not sleep");
	pthread_kill(reader.thread, SIGUSR1);
	CHECK(bg_returned_within(&reader, 1000), "signal did not wake the reader");
	CHECK(reader.ret == -1 && reader.err == EINTR, "read returned %zd, expected -1 with EINTR",
	      reader.ret);
	close(w);
	return 0;
}

/* Test 13 (R9) - Con trỏ user không hợp lệ thì trả về -EFAULT */
int t13(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY | O_NONBLOCK);
	void *volatile bad = (void *)1;
	char buf[16];

	CHECK(write(w, bad, 10) == -1 && errno == EFAULT, "write from a bad pointer: no EFAULT");
	CHECK(read(r, buf, 16) == -1 && errno == EAGAIN, "failed write still stored data");

	CHECK(write(w, "hello", 5) == 5, "write failed");
	CHECK(read(r, bad, 5) == -1 && errno == EFAULT, "read into a bad pointer: no EFAULT");
	CHECK(read(r, buf, 16) == 5 && memcmp(buf, "hello", 5) == 0, "failed read lost the data");
	return 0;
}

static short poll_now(int fd)
{
	struct pollfd p = { .fd = fd, .events = POLLIN | POLLOUT };

	poll(&p, 1, 0);
	return p.revents & (POLLIN | POLLOUT);
}

/* Test 14 (R10) - poll báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống */
int t14(void)
{
	int w = open_dev(DEV0, O_WRONLY), r = open_dev(DEV0, O_RDONLY | O_NONBLOCK);

	CHECK(poll_now(r) == POLLOUT, "empty: expected writable only");
	CHECK(write(w, "x", 1) == 1, "write failed");
	CHECK(poll_now(r) == (POLLIN | POLLOUT), "some data: expected readable and writable");
	CHECK(fill(w, CAP - 1) == 0, "fill failed");
	CHECK(poll_now(r) == POLLIN, "full: expected readable only");
	return 0;
}

/* Test 15 (R11) - rmmod bị từ chối khi còn file đang mở */
int t15(void)
{
	int fd = open_dev(DEV0, O_RDONLY);

	CHECK(system("rmmod sbpipe 2>/dev/null") != 0, "rmmod succeeded while a file was open");
	close(fd);
	CHECK(system("rmmod sbpipe") == 0, "rmmod failed after the file was closed");
	for (int i = 0; i < 100 && access(DEV0, F_OK) == 0; i++)
		msleep(20);
	CHECK(access(DEV0, F_OK) != 0 && access(DEV1, F_OK) != 0, "device nodes left behind");
	CHECK(access("/sys/class/sbpipe", F_OK) != 0, "device class left behind");
	return 0;
}
