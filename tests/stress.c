#include "sbtest.h"

#include <stdint.h>

#define WRITERS 6
#define READERS 6
#define MAGIC   0x53425031u
#define MAXSEQ  (1u << 23)                /* Số bản ghi tối đa cho mối tiến trình viết */

/* struct rec là một bản ghi giúp tự kiểm tra thứ tự đảm bảo mỗi bản ghi chỉ được đọc 1 lần*/
struct rec {
	uint32_t magic;
	uint32_t writer;		/* Thread viết*/
	uint32_t seq;			/* Số thứ tự bản ghi */
	uint32_t check;			/*  */
};

/* Hàm kiểm tra writer và seq để phát hiện dữ liệu có bị hư hỏng khi truyền hay không */
static uint32_t check_of(uint32_t writer, uint32_t seq)
{
	return (writer * 2654435761u) ^ (seq * 40503u) ^ MAGIC;
}

static int wfd[WRITERS], rfd[READERS];			/* fd */
static atomic_uchar *seen[WRITERS];      		/* seen[w][seq] số lần bản ghi seq từ thread w được nhận */
static uint32_t sent[WRITERS];           		/* sent[w] số bản ghi w viết */
static atomic_int stop;							/* Được đặt đến 1 sau khi hết thời gian chạy */
static atomic_long damaged, twice, partial;		/* Chỉ số cho các lỗi: bản ghi bị hư hỏng, nhận 2 lần và nhận 1 phần bản ghi  */

/* Hàm thread viết */
static void *writer_thread(void *arg)
{
	int id = (int)(long)arg, fd = wfd[id];
	uint32_t seq = 0;

	while (!atomic_load(&stop) && seq < MAXSEQ) {
		struct rec r = { MAGIC, id, seq, check_of(id, seq) };

		if (write(fd, &r, sizeof(r)) != sizeof(r)) {		
			atomic_fetch_add(&partial, 1);   				/* bản ghi không ghi toàn bộ */
			break;
		}
		seq++;
	}
	sent[id] = seq;
	close(fd);
	return NULL;
}

/* Hàm thread đọc */
static void *reader_thread(void *arg)
{
	int fd = rfd[(long)arg];
	struct rec buf[8];
	ssize_t n;

	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		if (n % sizeof(struct rec))									/* Giá trị nhận về không phải là bội kích thước struct rec */
			atomic_fetch_add(&partial, 1);
		for (int i = 0; i < n / (int)sizeof(struct rec); i++) {
			struct rec *r = &buf[i];

			if (r->magic != MAGIC || r->writer >= WRITERS || r->seq >= MAXSEQ ||
			    r->check != check_of(r->writer, r->seq))
				atomic_fetch_add(&damaged, 1);
			else if (atomic_fetch_add(&seen[r->writer][r->seq], 1) != 0)
				atomic_fetch_add(&twice, 1);
		}
	}
	close(fd);
	return NULL;
}

int t16(void)
{
	pthread_t wt[WRITERS], rt[READERS];
	long lost = 0, total = 0;

	printf("  %d writers, %d readers, %d s\n", WRITERS, READERS, stress_secs);
	for (int w = 0; w < WRITERS; w++)
		seen[w] = calloc(MAXSEQ, 1);

	for (int w = 0; w < WRITERS; w++)
		wfd[w] = open_dev(DEV0, O_WRONLY);
	for (int r = 0; r < READERS; r++)
		rfd[r] = open_dev(DEV0, O_RDONLY);

	for (int r = 0; r < READERS; r++)
		pthread_create(&rt[r], NULL, reader_thread, (void *)(long)r);
	for (int w = 0; w < WRITERS; w++)
		pthread_create(&wt[w], NULL, writer_thread, (void *)(long)w);

	for (int s = 1; s <= stress_secs; s++) {
		sleep(1);
		if (s % 10 == 0)
			printf("  %d s ...\n", s);
	}
	atomic_store(&stop, 1);
	for (int w = 0; w < WRITERS; w++)
		pthread_join(wt[w], NULL);
	for (int r = 0; r < READERS; r++)
		pthread_join(rt[r], NULL);

	for (int w = 0; w < WRITERS; w++) {
		total += sent[w];
		for (uint32_t s = 0; s < sent[w]; s++)
			if (seen[w][s] == 0)
				lost++;
	}
	printf("  records written %ld: damaged %ld, read twice %ld, lost %ld, split %ld\n",
	       total, atomic_load(&damaged), atomic_load(&twice), lost, atomic_load(&partial));
	CHECK(total > 0, "nothing was written");
	CHECK(atomic_load(&damaged) == 0 && atomic_load(&twice) == 0 && lost == 0 &&
	      atomic_load(&partial) == 0, "data was damaged, duplicated, lost or split");
	return 0;
}
