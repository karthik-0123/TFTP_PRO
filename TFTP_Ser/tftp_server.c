#include "tftp_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RRQ 1
#define WRQ 2
#define DATA 3
#define ACK 4
#define ERROR 5
#define BLOCK_SIZE 512

static unsigned short read_u16(const unsigned char *b)
{
    return (unsigned short)(((unsigned short)b[0] << 8) | (unsigned short)b[1]);
}

static void write_u16(unsigned char *b, unsigned short v)
{
    b[0] = (unsigned char)(v >> 8);
    b[1] = (unsigned char)(v & 255);
}

void send_response(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, int opcode)
{
    if (opcode == RRQ) {
        FILE *fp = fopen(filename, "rb");
        if (fp == NULL) {
            unsigned char err[516];
            const char *msg = "File not found";
            size_t mlen = strlen(msg);
            write_u16(err, ERROR);
            write_u16(err + 2, 1);
            memcpy(err + 4, msg, mlen + 1);
            sendto(sockfd, err, 5 + mlen, 0, (struct sockaddr *)&client_addr, client_len);
            return;
        }

        unsigned char pkt[4 + BLOCK_SIZE];
        unsigned char ack[4];
        unsigned short block = 1;

        while (1) {
            size_t bytes = fread(pkt + 4, 1, BLOCK_SIZE, fp);
            write_u16(pkt, DATA);
            write_u16(pkt + 2, block);

            sendto(sockfd, pkt, 4 + bytes, 0, (struct sockaddr *)&client_addr, client_len);

            ssize_t r = recvfrom(sockfd, ack, sizeof(ack), 0, (struct sockaddr *)&client_addr, &client_len);
            if (r < 4 || read_u16(ack) != ACK || read_u16(ack + 2) != block) {
                printf("Download failed or bad ACK\n");
                break;
            }

            if (bytes < BLOCK_SIZE) {
                printf("Sent '%s'\n", filename);
                break;
            }
            block++;
        }

        fclose(fp);
    } else if (opcode == WRQ) {
        unsigned char ack[4];
        write_u16(ack, ACK);
        write_u16(ack + 2, 0);
        sendto(sockfd, ack, sizeof(ack), 0, (struct sockaddr *)&client_addr, client_len);
    }
}

void receive_response(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, int opcode)
{
    if (opcode == WRQ) {
        FILE *fp = fopen(filename, "wb");
        if (fp == NULL) {
            perror("fopen");
            return;
        }

        unsigned char pkt[4 + BLOCK_SIZE];
        unsigned char ack[4];
        unsigned short expected = 1;

        while (1) {
            ssize_t r = recvfrom(sockfd, pkt, sizeof(pkt), 0, (struct sockaddr *)&client_addr, &client_len);
            if (r < 4 || read_u16(pkt) != DATA || read_u16(pkt + 2) != expected) {
                printf("Upload failed or unexpected block\n");
                break;
            }

            size_t bytes = (size_t)(r - 4);
            if (bytes > 0) {
                fwrite(pkt + 4, 1, bytes, fp);
            }

            write_u16(ack, ACK);
            write_u16(ack + 2, expected);
            sendto(sockfd, ack, sizeof(ack), 0, (struct sockaddr *)&client_addr, client_len);

            if (bytes < BLOCK_SIZE) {
                printf("Received '%s'\n", filename);
                break;
            }
            expected++;
        }

        fclose(fp);
    } else if (opcode == RRQ) {
        (void)sockfd;
        (void)client_addr;
        (void)client_len;
        (void)filename;
    }
}

int start_server(tftp_server_t *server, char *ip, int port)
{
    server->sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (server->sockfd < 0) {
        perror("socket");
        return -1;
    }

    memset(&server->addr, 0, sizeof(server->addr));
    server->addr.sin_family = AF_INET;
    server->addr.sin_port = htons((unsigned short)port);

    if (ip != NULL && ip[0] != '\0') {
        if (inet_pton(AF_INET, ip, &server->addr.sin_addr) != 1) {
            printf("Invalid IP address\n");
            close(server->sockfd);
            server->sockfd = -1;
            return -1;
        }
        snprintf(server->server_ip, sizeof(server->server_ip), "%s", ip);
    } else {
        server->addr.sin_addr.s_addr = htonl(INADDR_ANY);
        snprintf(server->server_ip, sizeof(server->server_ip), "0.0.0.0");
    }

    server->addr_len = sizeof(server->addr);

    if (bind(server->sockfd, (struct sockaddr *)&server->addr, server->addr_len) < 0) {
        perror("bind");
        close(server->sockfd);
        server->sockfd = -1;
        return -1;
    }

    printf("Server listening on %s:%d\n", server->server_ip, port);
    return 0;
}

void process_request(tftp_server_t *server, struct sockaddr_in client_addr, socklen_t client_len, unsigned char *pkt, ssize_t len)
{
    if (len < 4) {
        return;
    }

    unsigned short opcode = read_u16(pkt);
    char filename[256];
    snprintf(filename, sizeof(filename), "%s", (char *)(pkt + 2));

    if (opcode == RRQ) {
        send_response(server->sockfd, client_addr, client_len, filename, RRQ);
        receive_response(server->sockfd, client_addr, client_len, filename, RRQ);
    } else if (opcode == WRQ) {
        send_response(server->sockfd, client_addr, client_len, filename, WRQ);
        receive_response(server->sockfd, client_addr, client_len, filename, WRQ);
    }
}

void run_server(tftp_server_t *server)
{
    unsigned char pkt[1000];

    while (1) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);

        ssize_t r = recvfrom(server->sockfd, pkt, sizeof(pkt), 0,(struct sockaddr *)&client_addr, &client_len);
        if (r < 4) {
            continue;
        }

        process_request(server, client_addr, client_len, pkt, r);
    }
}

void stop_server(tftp_server_t *server)
{
    if (server->sockfd >= 0) {
        close(server->sockfd);
        server->sockfd = -1;
    }
    server->server_ip[0] = '\0';
}

int main(void)
{
    tftp_server_t server;
    memset(&server, 0, sizeof(server));
    server.sockfd = -1;

    if (start_server(&server, "127.0.0.1", 6969) < 0) {
        return 1;
    }

    run_server(&server);
    stop_server(&server);
    return 0;
}