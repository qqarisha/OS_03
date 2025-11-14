#define _GNU_SOURCE
#include <unistd.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <semaphore.h>
#include <string.h>
#include <time.h> 

#define BUFFER_SIZE 1024

typedef struct {
    char data[BUFFER_SIZE];
    size_t length;
    int has_data;
    int terminate;
} shared_data_t;

static void xwrite(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w <= 0) return;
        off += (size_t)w;
    }
}

static void reverse_string(char *str, size_t len) {
    if (len <= 1) return;
    
    size_t i = 0;
    size_t j = len - 1;
    
    while (i < j) {
        char temp = str[i];
        str[i] = str[j];
        str[j] = temp;
        i++;
        j--;
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        xwrite(STDERR_FILENO, "Usage: child1 <filename> <shm_name> <sem_name>\n", 47);
        return 1;
    }
    
    const char *filename = argv[1];
    const char *shm_name = argv[2];
    const char *sem_name = argv[3];
    
    int file = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (file == -1) {
        xwrite(STDERR_FILENO, "Error: open file failed\n", 24);
        return 1;
    }
    
    int shm_fd = shm_open(shm_name, O_RDWR, 0666);
    if (shm_fd == -1) {
        xwrite(STDERR_FILENO, "Error: shm_open failed\n", 23);
        close(file);
        return 1;
    }
    
    shared_data_t *shm = mmap(NULL, sizeof(shared_data_t), PROT_READ | PROT_WRITE, 
                             MAP_SHARED, shm_fd, 0);
    if (shm == MAP_FAILED) {
        xwrite(STDERR_FILENO, "Error: mmap failed\n", 19);
        close(file);
        close(shm_fd);
        return 1;
    }
    
    sem_t *sem = sem_open(sem_name, 0);
    if (sem == SEM_FAILED) {
        xwrite(STDERR_FILENO, "Error: sem_open failed\n", 23);
        close(file);
        munmap(shm, sizeof(shared_data_t));
        close(shm_fd);
        return 1;
    }
    
    char buffer[BUFFER_SIZE];
    
    while (1) {
        if (sem_wait(sem) == -1) {
            xwrite(STDERR_FILENO, "Error: sem_wait failed\n", 23);
            break;
        }
        
        if (shm->terminate) {
            sem_post(sem);
            break;
        }
        
        if (shm->has_data) {
            memcpy(buffer, shm->data, shm->length);
            size_t length = shm->length;
            shm->has_data = 0;
            
            sem_post(sem);
            
            size_t str_len_val = length;
            if (str_len_val > 0 && buffer[str_len_val - 1] == '\n') {
                str_len_val--;
            }
            
            if (str_len_val > 0) {
                reverse_string(buffer, str_len_val);
            }
            
            xwrite(file, buffer, length);
            xwrite(STDOUT_FILENO, buffer, length);
        } else {
            sem_post(sem);
            struct timespec req = {0, 10000000}; // 10ms задержка
            nanosleep(&req, NULL);
        }
    }
    
    close(file);
    munmap(shm, sizeof(shared_data_t));
    close(shm_fd);
    sem_close(sem);
    
    return 0;
}