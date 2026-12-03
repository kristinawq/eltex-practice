# Кросс-задание 2: управление такси (fork + select + timerfd + socketpair)

Опорный пункт — программа `taxi` с CLI, привязанная к терминалу. Каждая команда `create_driver`
создаёт отдельный процесс (driver). Driver получает задачи и «занят» заданное число секунд.

## Сборка и запуск

    make
    ./taxi

## Команды CLI

| Команда | Действие |
|---|---|
| `create_driver` | `fork()` нового driver, печатает его PID |
| `send_task <pid> <секунды>` | назначает задачу (1..86400). Если driver занят — ответ `ERROR Busy <осталось>` |
| `get_status <pid>` | `Available` или `Busy <осталось секунд>` |
| `get_drivers` | PID и статус всех driver из этого CLI |
| `help`, `exit` | справка, выход (также Ctrl+D, Ctrl+C) |

## Как устроено

- **IPC:** `socketpair(AF_UNIX, SOCK_STREAM)` — по одной двунаправленной паре на каждого driver.
  Обмен текстовыми строками: `TASK <сек>` / `STATUS` → `OK` / `ERROR Busy N` / `Busy N` / `Available`.
- **Мультиплексирование:** `select` (в задании 7 использовались epoll и poll).
  CLI ждёт stdin и сокеты всех driver; driver ждёт сокет CLI и timerfd.
- **Таймер:** `timerfd_create` + однократный `timerfd_settime`; driver спит в `select` без цикла
  ожидания, по срабатыванию таймера состояние меняется на `Available`.
- **Завершение:** при `exit`/Ctrl+C/SIGTERM CLI закрывает сокеты, driver видит EOF и выходит,
  CLI делает `waitpid` (зомби не остаются). Driver игнорирует SIGINT (Ctrl+C уходит всей группе).
  Если driver убит извне, CLI замечает EOF и пишет об этом.

## Файлы

- `cli.c` — CLI, список driver, fork, запросы
- `driver.c` — цикл driver (select + timerfd)
- `taxi_proto.c/.h` — разбор команд, состояние driver, буфер строк
- `tests/test_taxi.c` — Unity-тесты (14 шт., включая интеграцию с настоящим процессом driver; root не нужен)

## Тесты

    make test
