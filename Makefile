# ps5-retro-trophies — standalone PS5 RetroAchievements Trophy Card + Exit-Sync payload
# Copyright (C) 2026 natko
# SPDX-License-Identifier: GPL-3.0-or-later

SHELL := /bin/bash

.PHONY: all build clean

all: build

build:
	@bash scripts/build.sh

clean:
	@rm -rf build dist/ps5-retro-trophies.elf
