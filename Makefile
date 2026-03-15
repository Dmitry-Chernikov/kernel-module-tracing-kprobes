obj-m += vfs_rename.o

# Добавляем флаги для отладки
# -O2 уровень оптимизации
# -g вывод отладочной информации
# -DDEBUG макрос DDEBUG добавляет дополнительный код в заголовок ядра
ccflags-y := -Wall

SHELL := $(shell which bash)

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

.PHONY: help init all clean install load unload logs

help:
	@printf "%s\n" \
		"Targets:" \
		"	init 	- Установка зависимостей для сборки модуля ядра Linux (семейство Debian/RHEL)" \
		"	all 	- Сборка модуля ядра" \
		"	clean 	- Очистка проекта" \
		"	install - Установка модуля в системное дерево модулей и обновление depmod" \
		"	load 	- Загрузка модуля в работающее ядро" \
		"	unload 	- Выгрузка модуля из ядра" \
		"	logs 	- Просмотр логов"

init:
	@set -euo pipefail; \
	echo "Detecting distro/package manager..."; \
	if command -v apt-get >/dev/null 2>&1; then \
		echo "Using apt (Debian/Ubuntu)"; \
		sudo apt-get update; \
		sudo apt-get install -y --no-install-recommends \
			build-essential \
			dkms \
			kmod \
			bc \
			bison \
			flex \
			libelf-dev \
			libssl-dev \
			dwarves \
			"linux-headers-$$(uname -r)"; \
	elif command -v dnf >/dev/null 2>&1; then \
		echo "Using dnf (RHEL/Fedora family)"; \
		sudo dnf -y install \
			gcc \
			make \
			dkms \
			kmod \
			bc \
			bison \
			flex \
			elfutils-libelf-devel \
			openssl-devel \
			dwarves \
			"kernel-devel-$$(uname -r)" \
			"kernel-headers-$$(uname -r)" || \
		sudo dnf -y install \
			gcc \
			make \
			dkms \
			kmod \
			bc \
			bison \
			flex \
			elfutils-libelf-devel \
			openssl-devel \
			dwarves \
			kernel-devel \
			kernel-headers; \
	elif command -v yum >/dev/null 2>&1; then \
		echo "Using yum (RHEL/CentOS family)"; \
		sudo yum -y install \
			gcc \
			make \
			dkms \
			kmod \
			bc \
			bison \
			flex \
			elfutils-libelf-devel \
			openssl-devel \
			dwarves \
			"kernel-devel-$$(uname -r)" \
			"kernel-headers-$$(uname -r)" || \
		sudo yum -y install \
			gcc \
			make \
			dkms \
			kmod \
			bc \
			bison \
			flex \
			elfutils-libelf-devel \
			openssl-devel \
			dwarves \
			kernel-devel \
			kernel-headers; \
	else \
		echo "ERROR: supported package managers not found (apt-get/dnf/yum)."; \
		echo "This Makefile supports Debian- and RHEL-based systems."; \
		exit 1; \
	fi; \
	echo "Done."

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

# Устанавливает модуль в системное дерево модулей
install: all
	sudo $(MAKE) -C $(KDIR) M=$(PWD) modules_install
	sudo depmod -a

# Загружает модуль в работающий ядро
load: all
	@if ! command -v sudo >/dev/null; then \
		echo "Error: sudo required to load module"; \
		exit 1; \
	fi
	sudo insmod vfs_rename.ko

# Выгружает модуль из ядра
unload:
	sudo rmmod vfs_rename

# Просмотр логов
logs:
	sudo dmesg | tail -20
