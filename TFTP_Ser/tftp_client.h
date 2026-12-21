#ifndef SERVER_H
#define SERVER_H

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

typedef struct {
    int sockfd;
    struct sockaddr_in addr;
    socklen_t addr_len;
    char server_ip[INET_ADDRSTRLEN];
} tftp_server_t;

// Function prototypes
int start_server(tftp_server_t *server, char *ip, int port);
void run_server(tftp_server_t *server);
void stop_server(tftp_server_t *server);
void process_request(tftp_server_t *server, struct sockaddr_in client_addr, socklen_t client_len, unsigned char *pkt, ssize_t len);

void send_response(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, int opcode);
void receive_response(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, int opcode);

#endif
