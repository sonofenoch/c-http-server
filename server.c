#include <fcntl.h>
#include <glib.h> // for hash table storing our headers for quick lookup
#include <netinet/in.h>
#include <netinet/ip.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_HEADER_SIZE                                                        \
  8192 // Set by standard. There can be any number of headers, but each header
       // cannot be greater than 8kb
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))

#define handle_error(msg)                                                      \
  do {                                                                         \
    perror(msg);                                                               \
    exit(EXIT_FAILURE);                                                        \
  } while (0)

#define BACKLOG 3

char *read_html(FILE *packet, int content_length) {
  char *body = NULL;
  body = (char *)malloc(content_length);
  if (fread(body, 1, content_length, packet) == 0) {
    free(body);
    handle_error("could not read html...");
  }

  body[content_length] = '\0';
  return body;
}

// headers are read into the passed hashtable caller is reponsible for
// allocation and deallocation
void read_headers(FILE *packet, GHashTable *headers) {
  char *tmp = NULL;
  char *header_key = NULL;
  char *header_value = NULL;

  char buff[MAX_HEADER_SIZE] = {0};

  // Read all headers
  while (fgets(buff, sizeof(buff), packet) != 0) {
    // new line before body (if present)
    if (strcmp(buff, "\r\n") == 0) {
      break;
    }

    tmp = strchr(buff, ':');
    if (tmp != NULL) {
      *tmp = '\0';
      header_key = strdup(buff); // freed by destroy function of g_hash_table
      *tmp = ':';
      tmp += 2;
      tmp[strlen(tmp) - 2] = '\0'; // to remove the \r\n a the end
      header_value = strdup(tmp);  // freed by destroy function of g_hash_table
      g_hash_table_insert(headers, header_key, header_value);
    }
  }

  return;
}

void serveHtml(int *client_fd, const char *filename) {
  FILE *webpage = fopen(filename, "r");
  if (fseek(webpage, 0L, SEEK_END) != 0) {
    handle_error("could not seek to the end of the file");
    fclose(webpage);
  }

  long size = ftell(webpage);
  if (size == -1L) {
    fclose(webpage);
    handle_error("could not get size of file");
  }

  fseek(webpage, 0L, SEEK_SET);
  char *html = (char *)calloc(size + 1, sizeof(char));
  if (fread(html, 1, size, webpage) != size) {
    free(html);
    handle_error("error reading html file");
  }

  html[size] = '\0'; // ensure this is a valid c string
  char *t = NULL;
  t = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
  send(*client_fd, t, strlen(t), 0);
  send(*client_fd, html, size + 1, 0);
  fclose(webpage);
  free(html);
}

void *thread_func(void *client_sock) {
  int *client_fd = (int *)client_sock;
  FILE *packet =
      fdopen(*client_fd, "r"); // Using *FILE so we can read whole lines easier
  char *request_type = NULL;
  char *path = NULL;
  char *version = NULL;

  GDestroyNotify key_destroy = g_free;
  GDestroyNotify value_destroy = g_free;
  GHashTable *headers;
  headers = g_hash_table_new_full(g_str_hash, g_str_equal, key_destroy,
                                  value_destroy);

  if (packet == NULL) {
    handle_error("could not open client socket for reading\n");
  }

  char requestLine[MAX_HEADER_SIZE];
  fgets(requestLine, sizeof(requestLine),
        packet); // read first line. This line is formatted like this: {METHOD}
                 // {PATH} HTTP/{VERSION}

  request_type = strdup(strtok(requestLine, " "));
  path = strdup(strtok(NULL, " "));
  version = strdup(strtok(NULL, " "));

  read_headers(packet, headers);

  char *t = NULL;
  if (strcmp(request_type, "GET") == 0) {
    serveHtml(client_fd, "index.html");
  } else if (strcmp(request_type, "POST") == 0) {
    char *t = NULL;
    t = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
    send(*client_fd, t, strlen(t), 0);

    char message[256] = {0};
    char *hash_lookup = g_hash_table_lookup(headers, "Content-Type");
    char *content_type = "";
    if (hash_lookup) {
      content_type = strdup(hash_lookup);
    }

    sprintf(message, "Welcome to enoch's C socket http server!\nYou just made "
                     "a POST requst, here are the stats:\n");
    send(*client_fd, message, strlen(message), 0);

    sprintf(message, "\nHeaders:\n\n");
    send(*client_fd, message, strlen(message), 0);
    GHashTableIter iter;
    g_hash_table_iter_init(&iter, headers);

    gpointer header_key, header_val;
    while (g_hash_table_iter_next(&iter, &header_key, &header_val)) {
      sprintf(message, "%s: %s\n", (const char *)header_key,
              (const char *)header_val);
      send(*client_fd, message, strlen(message), 0);
    }

    if (strcmp(content_type, "") != 0) {
      sprintf(message, "\nReceived content type %s\n", content_type);
      send(*client_fd, message, strlen(message), 0);
      free(content_type);
    }

    int content_length = 0;
    char *tmpLookup = g_hash_table_lookup(headers, "Content-Length");
    if (tmpLookup != NULL) {
      content_length = atoi(tmpLookup);
    }

    if (content_length) {
      sprintf(message, "Received %d bytes of content\n", content_length);
      send(*client_fd, message, strlen(message), 0);
    }

  } else {
    t = "HTTP/1.1 504 BAD REQUEST\r\n\r\nmethod not supported...\r\n";
    send(*client_fd, t, strlen(t), 0);
  }

  fclose(packet);
  g_hash_table_destroy(headers);

  free(request_type);
  free(path);
  free(version);
  // g_hash_table_unref(headers);
  return NULL;
}

void start_server() {
  int server_fd, new_socket = 0;
  uint32_t ip = htonl(INADDR_LOOPBACK);
  uint16_t port = 8080;

  struct in_addr addr = {ip};
  struct sockaddr_in sockaddr;
  socklen_t sock_size = sizeof(sockaddr);
  memset(&sockaddr, 0, sizeof(struct sockaddr_in));

  sockaddr.sin_family = AF_INET;
  sockaddr.sin_addr = addr;
  sockaddr.sin_port = htons(port);

  server_fd = socket(AF_INET, SOCK_STREAM, 0);
  int opt = 1;
  setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  if (server_fd > 0) {
    if (bind(server_fd, (struct sockaddr *)&sockaddr, sizeof(sockaddr)) == 0) {
      printf("server successfully started :)\n");
    } else {
      handle_error("an error occured when trying to bind the address");
    }
    if (listen(server_fd, BACKLOG) == -1) {
      handle_error("an error occured when trying to listen");
    }

    while ((new_socket = accept(server_fd, (struct sockaddr *)&sockaddr,
                                &sock_size)) != 0) {
      if (new_socket < 0) {
        handle_error("couldn't accept new connections\n");
      }

      pthread_t sniffer;
      pthread_attr_t sniffer_attr;
      if (pthread_attr_init(&sniffer_attr)) {
        handle_error("an error occurred when calling pthread_attr_init");
      }

      if (pthread_create(&sniffer, &sniffer_attr, thread_func, &new_socket)) {
        handle_error("an error occurred when clling pthread_create");
      }

      pthread_join(sniffer, NULL);
      close(new_socket);
    }
  }

  close(server_fd);
}

int main(int argc, char **argv) {
  start_server();
  return 0;
}
