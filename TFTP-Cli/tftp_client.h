#ifndef TFTP_CLIENT_H
#define TFTP_CLIENT_H

#include <netinet/in.h>
#include <sys/socket.h>

typedef struct {
    int sockfd;                  /* UDP socket descriptor (-1 when disconnected) */
    struct sockaddr_in server_addr; /* Target server IPv4 address and port */
    socklen_t server_len;        /* Byte length of server_addr */
} tftp_client_t;

void connect_to_server(tftp_client_t *client, const char *ip, int port);
void put_file(tftp_client_t *client, const char *filename);
void get_file(tftp_client_t *client, const char *filename);
void disconnect(tftp_client_t *client);

#endif /* TFTP_CLIENT_H */