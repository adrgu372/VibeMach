# Invoke with: make -f Makefile -f user/ssh/sshd.mk TARGET=pi vibeos_root/bin/sshd
SSH_MONO := vendor/monocypher/src
SSH_INCLUDES := -I$(SSH_MONO) -I$(SSH_MONO)/optional
SSH_OBJS := $(BUILD_DIR)/user/sshd.kex.o $(BUILD_DIR)/user/ssh-mono.o $(BUILD_DIR)/user/ssh-ed25519.o
$(BUILD_DIR)/user/sshd.kex.o: user/bin/sshd.c user/ssh/sha256.h user/lib/vibe.h $(SSH_MONO)/monocypher.h $(SSH_MONO)/optional/monocypher-ed25519.h | $(BUILD_DIR)/user
	$(CC) $(USER_CFLAGS) $(SSH_INCLUDES) -c $< -o $@
$(BUILD_DIR)/user/ssh-mono.o: $(SSH_MONO)/monocypher.c $(SSH_MONO)/monocypher.h | $(BUILD_DIR)/user
	$(CC) $(USER_CFLAGS) $(SSH_INCLUDES) -c $< -o $@
$(BUILD_DIR)/user/ssh-ed25519.o: $(SSH_MONO)/optional/monocypher-ed25519.c $(SSH_MONO)/optional/monocypher-ed25519.h $(SSH_MONO)/monocypher.h | $(BUILD_DIR)/user
	$(CC) $(USER_CFLAGS) $(SSH_INCLUDES) -c $< -o $@
$(SYSROOT)/bin/sshd: $(BUILD_DIR)/user/crt0.o $(SSH_OBJS)
	$(LD) $(USER_LDFLAGS) $^ -o $@
	@echo "  Built /bin/sshd (SSH development server)"
