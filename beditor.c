#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/types.h>

#define BEDITOR_VERSION "0.0.1"

#define CTRL_KEY(k) ((k) & 0x1f)

typedef struct {
  int size;
  char *chars;
} erow;

struct editor_config {
  int cx;
  int cy;
  int screenrows;
  int screencols;
  int numrows;
  erow row;
  struct termios orig_termios;
};

struct editor_config E;

void die(const char *s)
{
  write(STDOUT_FILENO, "\x1b[2J", 4);
  write(STDOUT_FILENO, "\x1b[H", 3);

  perror(s);
  exit(1);
}

void disable_raw_mode()
{
  if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &E.orig_termios) == -1)
    die("tcsetattr");
}

void enable_raw_mode()
{
  if (tcgetattr(STDIN_FILENO, &E.orig_termios) == -1)
    die("tcgetattr");
  atexit(disable_raw_mode);
  struct termios raw = E.orig_termios;

  raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
  raw.c_oflag &= ~(OPOST);
  raw.c_cflag |= (CS8);
  raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);

  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 1;

  if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1)
    die("tcsetattr");
}

char editor_read_key()
{
  int nread;
  char c;
  while((nread = read(STDIN_FILENO, &c, 1)) != 1) {
    if(nread == -1 && errno != EAGAIN)
      die("read");
  }
  return c;
}

int get_cursor_pos(int *rows, int *cols)
{
  char buf[32];
  unsigned int i = 0;

  if(write(STDOUT_FILENO, "\x1b[6n", 4) != 4)
    return -1;

  while(i < sizeof(buf) - 1) {
    if(read(STDOUT_FILENO, &buf[i], 1) != 1)
      break;
    if(buf[i] == 'R')
      break;
    i++;
  }
  buf[i] = '\0';

  if(buf[0] != '\x1b' || buf[1] != '[')
    return -1;
  if(sscanf(&buf[2], "%d:%d",  rows, cols) != 2)
    return -1;

  return 0;
}

struct abuf {
  char *b;
  int len;
};

#define ABUF_INIT {NULL, 0}

void ab_append(struct abuf *ab, const char *s, int len)
{
  char *new = realloc(ab->b, ab->len + len);

  if(new == NULL)
    return;

  memcpy(&new[ab->len], s, len);
  ab->b = new;
  ab->len += len;
}

void ab_free(struct abuf *ab)
{
  free(ab->b);
}

int get_window_size(int *rows, int *cols)
{
  struct winsize ws;
  if(ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
    if(write(STDOUT_FILENO, "\xb1[999C\x1b[999B", 12) != 12)
      return -1;
    return get_cursor_pos(rows, cols);
  }
  else {
    *cols = ws.ws_col;
    *rows = ws.ws_row;
    return 0;
  }
}

void editor_open()
{
  char *line = "Hello, World!\n";
  ssize_t linelen = 13;

  E.row.size = linelen;
  E.row.chars = malloc(linelen + 1);
  memcpy(E.row.chars, line, linelen);
  E.row.chars[linelen] = '\0';
  E.numrows = 1;
}

void editor_draw_rows(struct abuf *ab)
{
  for(int y = 0; y < E.screenrows; y++) {
    if(y >= E.numrows) {
      if(y == E.screenrows / 3) {
        char welcome[80];
        int welcomelen = snprintf(welcome, sizeof(welcome),
                                  "beditor -- version %s", BEDITOR_VERSION);
        if(welcomelen > E.screencols)
          welcomelen = E.screencols;
        int padding = (E.screencols - welcomelen) / 2;
        if(padding) {
          ab_append(ab, "~", 1);
          padding--;
        }
        while(padding--)
          ab_append(ab, " ", 1);
        ab_append(ab, welcome, welcomelen);
      }
      else {
        ab_append(ab, "~", 1);
      }
    }
    else {
      int len = E.row.size;
      if(len > E.screencols)
        len = E.screencols;
      ab_append(ab, E.row.chars, len);
    }

    ab_append(ab, "\x1b[K", 3);
    if(y < E.screenrows - 1)
      ab_append(ab, "\r\n", 2);
  }
}

void editor_refresh_screen()
{
  struct abuf ab = ABUF_INIT;

  ab_append(&ab, "\x1b[?25l", 6);
  ab_append(&ab, "\x1b[H", 3);

  editor_draw_rows(&ab);

  char buf[32];
  snprintf(buf, sizeof(buf), "\x1b[%d;%dH", E.cy + 1, E.cx + 1);
  ab_append(&ab, buf, strlen(buf));

  ab_append(&ab, "\x1b[?25h", 6);

  write(STDOUT_FILENO, ab.b, ab.len);
  ab_free(&ab);
}

void editor_move_cursor(int key)
{
  switch(key) {
    case CTRL_KEY('b'):
      if(E.cx != 0)
        E.cx--;
      break;
    case CTRL_KEY('f'):
      if(E.cx != E.screencols - 1)
        E.cx++;
      break;
    case CTRL_KEY('p'):
      if(E.cy != 0)
        E.cy--;
      break;
    case CTRL_KEY('n'):
      if(E.cy != E.screenrows - 1)
        E.cy++;
      break;

    case CTRL_KEY('d'):
      while(E.cy != E.screenrows - 1)
        E.cy++;
      break;

    case CTRL_KEY('u'):
      while(E.cy != 0)
        E.cy--;
      break;
  }
}

void editor_process_keypress()
{
  char c = editor_read_key();
  switch(c) {
    case CTRL_KEY('q'):
      write(STDOUT_FILENO, "\x1b[2J", 4);
      write(STDOUT_FILENO, "\x1b[H", 3);
      exit(0);
      break;

    case CTRL_KEY('b'):
    case CTRL_KEY('f'):
    case CTRL_KEY('p'):
    case CTRL_KEY('n'):

    case CTRL_KEY('d'):
    case CTRL_KEY('u'):
      editor_move_cursor(c);
      break;
  }
}

void init_editor()
{
  E.cx = 0;
  E.cy = 0;
  E.numrows = 0;

  if(get_window_size(&E.screenrows, &E.screencols) == -1)
    die("get_window_size");
}

int main()
{
  enable_raw_mode();
  init_editor();
  editor_open();

  while(1) {
    editor_process_keypress();
    editor_refresh_screen();
  }

  return 0;
}
