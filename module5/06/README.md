# Модуль 5, задание 6: фильтрация исходящих пакетов по IP (netfilter)

## Что сделано

Написан модуль ядра `ipblock`, который отбрасывает исходящие IPv4-пакеты, если адрес назначения есть в чёрном списке.

- Модуль регистрирует netfilter-хук `NF_INET_LOCAL_OUT` с приоритетом `NF_IP_PRI_FIRST`. Для пакета из списка хук возвращает `NF_DROP`, и пакет не отправляется. Остальные пакеты проходят без изменений (`NF_ACCEPT`).
- Список управляется через файл `/proc/ipblock`:

| Действие | Команда |
|----------|---------|
| Добавить адрес | `echo "add 1.1.1.1" \| sudo tee /proc/ipblock` |
| Удалить адрес | `echo "del 1.1.1.1" \| sudo tee /proc/ipblock` |
| Очистить список | `echo "clear" \| sudo tee /proc/ipblock` |
| Показать список | `cat /proc/ipblock` |

- Для каждого адреса модуль считает, сколько пакетов отброшено. Счётчик виден в выводе `cat /proc/ipblock`, это удобно для проверки.
- Читать файл может любой пользователь, изменять список только root (права `0644`).

## Особенности реализации

1. **Структура обработчика под современное ядро.** Хук имеет сигнатуру `(void *priv, struct sk_buff *skb, const struct nf_hook_state *state)`, регистрация через `nf_register_net_hook(&init_net, ...)`.
2. **Безопасный список.** Список хранится как RCU-список. Хук, который вызывается на каждый пакет, читает его без блокировок, а изменения защищены мьютексом. Удалённые записи освобождаются через `kfree_rcu()`, поэтому хук не может обратиться к уже освобождённой памяти.
3. **Проверка адреса.** Адрес разбирается через `in4_pton()`. Неверный адрес отклоняется с ошибкой `-EINVAL`.
4. **Проверка команд.** Неизвестная команда, команда без адреса и слишком длинная строка отклоняются с `-EINVAL`. Повторное добавление даёт `-EEXIST`, удаление отсутствующего адреса `-ENOENT`.
5. **Ограничение размера списка.** В списке может быть не более 64 адресов (`MAX_BLOCKED`), иначе `-ENOSPC`. Пользователь не может исчерпать память ядра.
6. **Корректная выгрузка.** Сначала удаляется файл в `/proc`, затем снимается хук, затем выполняется `synchronize_rcu()`, и только после этого освобождаются записи списка.
7. **Вывод списка через `seq_file`,** поэтому большой список читается корректно, в том числе по частям.

Ограничения: модуль фильтрует только IPv4 и только в основном сетевом пространстве имён (`init_net`).


## Проверка работоспособности

Загрузка:

```bash
make
sudo insmod ipblock.ko
lsmod | grep ipblock
cat /proc/ipblock
sudo dmesg | tail -n 3
```

Ожидается: модуль в списке, `Blocked IPv4 addresses: 0`, в `dmesg` строка `ipblock: loaded, control file /proc/ipblock`.

Адрес доступен до блокировки:

```bash
ping -c 2 1.1.1.1
```

Ожидается: пакеты доходят, потерь нет.

Добавление адреса в чёрный список и проверка блокировки:

```bash
echo "add 1.1.1.1" | sudo tee /proc/ipblock
cat /proc/ipblock
ping -c 3 1.1.1.1
cat /proc/ipblock
sudo dmesg | tail -n 3
```

Ожидается: `ping` завершается ошибкой `Operation not permitted` и потерей пакетов, счётчик `dropped` в `/proc/ipblock` растёт, в `dmesg` есть `ipblock: dropped packet to 1.1.1.1`.

Другие адреса не затронуты:

```bash
ping -c 2 8.8.8.8
```

Ожидается: пакеты доходят, потому что блокируется только адрес из списка.

Добавление второго адреса и просмотр списка:

```bash
echo "add 8.8.8.8" | sudo tee /proc/ipblock
cat /proc/ipblock
```

Удаление адреса:

```bash
echo "del 1.1.1.1" | sudo tee /proc/ipblock
cat /proc/ipblock
ping -c 2 1.1.1.1
```

Ожидается: адрес пропал из списка, `ping` снова работает.

Проверка ошибок:

```bash
echo "add 999.1.1.1" | sudo tee /proc/ipblock
echo "add abc" | sudo tee /proc/ipblock
echo "add" | sudo tee /proc/ipblock
echo "foo 1.1.1.1" | sudo tee /proc/ipblock
echo "add 8.8.8.8" | sudo tee /proc/ipblock
echo "del 9.9.9.9" | sudo tee /proc/ipblock
echo "add 1.1.1.1" > /proc/ipblock
```

Ожидается по порядку: `Invalid argument` (неверный адрес), `Invalid argument`, `Invalid argument` (нет адреса), `Invalid argument` (неизвестная команда), `File exists` (адрес уже в списке), `No such file or directory` (такого адреса нет), `Permission denied` (без `sudo`).

Очистка и выгрузка:

```bash
echo "clear" | sudo tee /proc/ipblock
cat /proc/ipblock
sudo rmmod ipblock
ls /proc/ipblock
ping -c 2 8.8.8.8
sudo dmesg | tail -n 3
make clean
```

Ожидается: список пуст, после выгрузки файла `/proc/ipblock` нет, `ping` работает, в `dmesg` есть `ipblock: unloaded`.

## Скриншоты

### Загрузка модуля
![insmod](screenshots/01_insmod.png)

### Блокировка адреса
![block](screenshots/02_block.png)

### Список и удаление
![list del](screenshots/03_list_del.png)

### Проверка ошибок
![errors](screenshots/04_errors.png)

### Выгрузка модуля
![rmmod](screenshots/05_rmmod.png)
