# SPDX-License-Identifier: Unlicense
# VibeSolaris portable Makefile
#
# Kept compatible with classic Solaris make as well as GNU/BSD make.
# No GNU-only ?= or pattern rules are used.  Explicit -o paths are intentional:
# old Solaris make inference rules can otherwise put src/foo.o in the project root.
#
# build.sh normally supplies these variables on the command line.

CC = gcc
# Resolve optional dependency flags for direct `make` builds as well as build.sh.
# OpenSSH is not used by the TUI; SSH support is terminal I/O only.
PKG_CONFIG ?= pkg-config
CURL_CFLAGS = $(shell $(PKG_CONFIG) --cflags libcurl 2>/dev/null)
CRYPTO_CFLAGS = $(shell $(PKG_CONFIG) --cflags libcrypto 2>/dev/null)
CURL_LIBS = $(shell $(PKG_CONFIG) --libs libcurl 2>/dev/null)
CRYPTO_LIBS = $(shell $(PKG_CONFIG) --libs libcrypto 2>/dev/null)
# XQuartz installations may omit xproto/kbproto .pc dependencies even though
# the headers and libraries are present.  Keep pkg-config support, but provide
# a Darwin/XQuartz fallback so the GUI does not inherit empty X11 flags.
# Prefer a coherent X11 stack for both headers and libraries: never mix
# Homebrew libX11 with XQuartz libXtst (which also fails on XTest.h).  When
# pkg-config lacks xtst and XQuartz provides XTest.h + libXtst, use /opt/X11.
X11_PC_BOTH = $(shell $(PKG_CONFIG) --exists x11 xtst 2>/dev/null && echo yes || echo no)
X11_XQ_FULL = $(shell test -f /opt/X11/include/X11/extensions/XTest.h && ls /opt/X11/lib/libXtst.* >/dev/null 2>&1 && echo yes || echo no)
ifeq ($(X11_PC_BOTH),yes)
X11_CFLAGS = $(shell $(PKG_CONFIG) --cflags x11)
X11_XTST_CFLAGS = $(shell $(PKG_CONFIG) --cflags xtst)
X11_PKG_LIBS = $(shell $(PKG_CONFIG) --libs x11 xtst)
else ifeq ($(X11_XQ_FULL),yes)
X11_CFLAGS = -I/opt/X11/include
X11_XTST_CFLAGS = -I/opt/X11/include
X11_PKG_LIBS = -L/opt/X11/lib -lX11 -lXtst
else
X11_CFLAGS = $(shell $(PKG_CONFIG) --cflags x11 2>/dev/null)
X11_XTST_CFLAGS = $(shell $(PKG_CONFIG) --cflags xtst 2>/dev/null)
X11_PKG_LIBS = $(shell $(PKG_CONFIG) --libs x11 2>/dev/null) -lXtst
endif
X11_LOCAL_CFLAGS = $(X11_CFLAGS)
X11_LOCAL_LIBS = $(X11_PKG_LIBS)
CPPFLAGS = -Iinclude $(CURL_CFLAGS) $(CRYPTO_CFLAGS)
CFLAGS = -O2 -Wall -pthread
LDFLAGS =
X11_LIBS = $(X11_PKG_LIBS)

ifeq ($(strip $(CURL_LIBS)),)
CURL_LIBS = -lcurl
endif
ifeq ($(strip $(CRYPTO_LIBS)),)
CRYPTO_LIBS = -lcrypto
endif
CU_X11_DEFS = -DHAVE_X11 $(X11_CFLAGS) $(X11_XTST_CFLAGS)
THREAD_LIBS = -pthread

CORE = src/util.o src/project_md.o src/utf8.o src/http.o src/web.o src/graph.o src/config.o src/secure_config.o src/sha256.o src/oauth.o src/mcp.o src/provider.o src/agent.o src/subagent.o src/workflow.o src/coordinator.o src/tool_executor.o src/skill.o src/memory.o src/todo.o src/edit.o src/glob.o src/grep.o src/notebook.o src/monitor.o src/multi_edit.o src/lsp.o src/permission.o src/task.o src/slash.o src/tool_search.o src/hooks.o src/checkpoint.o src/auto_mode.o src/agent_team.o src/plugin.o src/code_review.o src/init_cmd.o src/keybindings.o src/settings.o src/project_index.o src/tui_theme.o src/tui_suggestions.o src/tui_editor.o src/reasoning.o src/rewind.o src/cost.o src/loop.o src/diff.o src/config_stubs.o src/security_review.o src/workflow_json.o src/schedule.o src/token_budget.o src/compaction.o src/retry.o src/workflow_engine.o src/cross_session.o src/phase9.o src/project_state.o src/conversation.o src/markdown.o src/stream_sanitize.o src/model_capabilities.o src/async_tools.o src/protocol.o

# The default build is the SSH-friendly TUI and does not require X11.
# Build the optional desktop frontend explicitly with `make vibesolaris-gui`.
all: vibesolaris

# The Wayland and Cocoa backends use only external commands, so they link
# into both binaries without adding library dependencies.  The non-X11
# computer_use build delegates to whichever backend the session offers.
vibesolaris: $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o src/tui.o src/tui_stream.o src/tui_compositor.o
	$(CC) $(LDFLAGS) -o vibesolaris $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o src/tui.o src/tui_stream.o src/tui_compositor.o $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS)

vibesolaris-gui: $(CORE) src/computer_use.o src/computer_use_wayland.o src/computer_use_cocoa.o src/gui.o src/gui_scroll.o src/gui_layout.o
	$(CC) $(LDFLAGS) -o vibesolaris-gui $(CORE) src/computer_use.o src/computer_use_wayland.o src/computer_use_cocoa.o src/gui.o src/gui_scroll.o src/gui_layout.o $(CURL_LIBS) $(CRYPTO_LIBS) $(X11_LIBS) $(THREAD_LIBS)

src/util.o: src/util.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/util.c -o src/util.o

src/project_md.o: src/project_md.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/project_md.c -o src/project_md.o

src/utf8.o: src/utf8.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/utf8.c -o src/utf8.o

src/http.o: src/http.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/http.c -o src/http.o

src/web.o: src/web.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/web.c -o src/web.o

src/graph.o: src/graph.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/graph.c -o src/graph.o

src/config.o: src/config.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/config.c -o src/config.o

src/secure_config.o: src/secure_config.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/secure_config.c -o src/secure_config.o

src/sha256.o: src/sha256.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/sha256.c -o src/sha256.o

src/oauth.o: src/oauth.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/oauth.c -o src/oauth.o

src/mcp.o: src/mcp.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/mcp.c -o src/mcp.o

src/provider.o: src/provider.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/provider.c -o src/provider.o

src/agent.o: src/agent.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/agent.c -o src/agent.o

src/subagent.o: src/subagent.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/subagent.c -o src/subagent.o

src/workflow.o: src/workflow.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/workflow.c -o src/workflow.o

src/project_state.o: src/project_state.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/project_state.c -o src/project_state.o

src/conversation.o: src/conversation.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/conversation.c -o src/conversation.o

src/tui.o: src/tui.c src/tui_stream.h include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui.c -o src/tui.o

src/tui_stream.o: src/tui_stream.c src/tui_stream.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui_stream.c -o src/tui_stream.o

src/tui_compositor.o: src/tui_compositor.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui_compositor.c -o src/tui_compositor.o

src/gui.o: src/gui.c src/gui_auth.inc src/gui_integrations.inc src/gui_chrome.inc src/gui_attachments.inc include/vibesolaris.h src/stream_sanitize.h src/gui_scroll.h src/gui_layout.h
	$(CC) $(CPPFLAGS) $(X11_CFLAGS) $(CFLAGS) -c src/gui.c -o src/gui.o

src/gui_scroll.o: src/gui_scroll.c src/gui_scroll.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/gui_scroll.c -o src/gui_scroll.o

src/gui_layout.o: src/gui_layout.c src/gui_layout.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/gui_layout.c -o src/gui_layout.o

src/stream_sanitize.o: src/stream_sanitize.c src/stream_sanitize.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/stream_sanitize.c -o src/stream_sanitize.o

src/markdown.o: src/markdown.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/markdown.c -o src/markdown.o

src/coordinator.o: src/coordinator.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/coordinator.c -o src/coordinator.o

src/tool_executor.o: src/tool_executor.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tool_executor.c -o src/tool_executor.o

src/skill.o: src/skill.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/skill.c -o src/skill.o

src/memory.o: src/memory.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/memory.c -o src/memory.o

src/todo.o: src/todo.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/todo.c -o src/todo.o

src/edit.o: src/edit.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/edit.c -o src/edit.o

src/glob.o: src/glob.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/glob.c -o src/glob.o

src/grep.o: src/grep.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/grep.c -o src/grep.o

src/notebook.o: src/notebook.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/notebook.c -o src/notebook.o

src/monitor.o: src/monitor.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/monitor.c -o src/monitor.o

src/multi_edit.o: src/multi_edit.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/multi_edit.c -o src/multi_edit.o

src/lsp.o: src/lsp.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/lsp.c -o src/lsp.o

src/permission.o: src/permission.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/permission.c -o src/permission.o

src/task.o: src/task.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/task.c -o src/task.o

src/slash.o: src/slash.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/slash.c -o src/slash.o

src/tool_search.o: src/tool_search.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tool_search.c -o src/tool_search.o

src/hooks.o: src/hooks.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/hooks.c -o src/hooks.o

src/computer_use.o: src/computer_use.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(CU_X11_DEFS) -c src/computer_use.c -o src/computer_use.o

src/computer_use_stub.o: src/computer_use.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHAVE_WAYLAND -DHAVE_COCOA -c src/computer_use.c -o src/computer_use_stub.o

src/checkpoint.o: src/checkpoint.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/checkpoint.c -o src/checkpoint.o

src/auto_mode.o: src/auto_mode.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/auto_mode.c -o src/auto_mode.o

src/agent_team.o: src/agent_team.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/agent_team.c -o src/agent_team.o

src/plugin.o: src/plugin.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/plugin.c -o src/plugin.o

src/code_review.o: src/code_review.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/code_review.c -o src/code_review.o

src/init_cmd.o: src/init_cmd.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/init_cmd.c -o src/init_cmd.o

src/keybindings.o: src/keybindings.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/keybindings.c -o src/keybindings.o

src/settings.o: src/settings.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/settings.c -o src/settings.o

src/project_index.o: src/project_index.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/project_index.c -o src/project_index.o

src/tui_theme.o: src/tui_theme.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui_theme.c -o src/tui_theme.o

src/tui_suggestions.o: src/tui_suggestions.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui_suggestions.c -o src/tui_suggestions.o

src/tui_editor.o: src/tui_editor.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/tui_editor.c -o src/tui_editor.o

src/reasoning.o: src/reasoning.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/reasoning.c -o src/reasoning.o

src/rewind.o: src/rewind.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/rewind.c -o src/rewind.o

src/cost.o: src/cost.c include/vibesolaris.h include/cost.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/cost.c -o src/cost.o

src/loop.o: src/loop.c include/vibesolaris.h include/loop.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/loop.c -o src/loop.o

src/diff.o: src/diff.c include/vibesolaris.h include/diff.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/diff.c -o src/diff.o

src/config_stubs.o: src/config_stubs.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/config_stubs.c -o src/config_stubs.o

src/security_review.o: src/security_review.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/security_review.c -o src/security_review.o

src/workflow_json.o: src/workflow_json.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/workflow_json.c -o src/workflow_json.o

src/schedule.o: src/schedule.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/schedule.c -o src/schedule.o

src/token_budget.o: src/token_budget.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/token_budget.c -o src/token_budget.o

src/compaction.o: src/compaction.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/compaction.c -o src/compaction.o

src/retry.o: src/retry.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/retry.c -o src/retry.o

src/workflow_engine.o: src/workflow_engine.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/workflow_engine.c -o src/workflow_engine.o

src/cross_session.o: src/cross_session.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/cross_session.c -o src/cross_session.o

src/phase9.o: src/phase9.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c src/phase9.c -o src/phase9.o

# Optional: Wayland Computer Use (Linux only)
src/computer_use_wayland.o: src/computer_use_wayland.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHAVE_WAYLAND -c src/computer_use_wayland.c -o src/computer_use_wayland.o

# Optional: Cocoa Computer Use (macOS only)
src/computer_use_cocoa.o: src/computer_use_cocoa.c include/vibesolaris.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHAVE_COCOA -c src/computer_use_cocoa.c -o src/computer_use_cocoa.o

clean:
	rm -f *.o src/*.o vibesolaris vibesolaris-gui

AGENT_SRCS = src/agent.c src/subagent.c src/workflow.c src/project_state.c src/conversation.c src/todo.c src/edit.c src/glob.c src/grep.c src/notebook.c src/monitor.c src/multi_edit.c src/lsp.c src/permission.c src/task.c src/slash.c src/tool_search.c src/hooks.c src/skill.c src/coordinator.c src/tool_executor.c src/computer_use.c src/checkpoint.c src/auto_mode.c src/agent_team.c src/plugin.c src/code_review.c src/init_cmd.c src/keybindings.c src/computer_use_wayland.c src/computer_use_cocoa.c src/tui_theme.c src/tui_suggestions.c src/tui_editor.c src/reasoning.c
AGENT_MCP_STUB = tests/mcp_stub.c
test-agent:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_lifecycle_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-lifecycle-test
	/tmp/vibesolaris-agent-lifecycle-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_strict_execution_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-strict-test
	/tmp/vibesolaris-agent-strict-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_compaction_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-compaction-test
	/tmp/vibesolaris-agent-compaction-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_native_tools_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-native-tools-test
	/tmp/vibesolaris-agent-native-tools-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_permission_enforcement_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-enforce-test
	/tmp/vibesolaris-agent-enforce-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_extended_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-extended-test
	/tmp/vibesolaris-agent-extended-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/graph_test.c src/graph.c -o /tmp/vibesolaris-graph-test
	/tmp/vibesolaris-graph-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/web_test.c src/web.c -o /tmp/vibesolaris-web-test
	/tmp/vibesolaris-web-test

test-agent-extended-tools:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_extended_tools_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-extended-tools-test
	/tmp/vibesolaris-agent-extended-tools-test

test-agent-plan-deferral:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_plan_deferral_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-plan-deferral-test
	/tmp/vibesolaris-agent-plan-deferral-test

test-subagent:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/subagent_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-subagent-test
	/tmp/vibesolaris-subagent-test

test-workflow:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/workflow_test.c src/workflow.c -o /tmp/vibesolaris-workflow-test
	/tmp/vibesolaris-workflow-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_workflow_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-workflow-test
	/tmp/vibesolaris-agent-workflow-test

test-project-state:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/project_state_test.c src/project_state.c src/workflow.c -o /tmp/vibesolaris-project-state-test
	/tmp/vibesolaris-project-state-test

test-conversation:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/conversation_test.c src/conversation.c -o /tmp/vibesolaris-conversation-test
	/tmp/vibesolaris-conversation-test

test-claude-oauth:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/oauth_claude_test.c src/oauth.c src/sha256.c -o /tmp/vibesolaris-oauth-claude-test
	/tmp/vibesolaris-oauth-claude-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/claude_provider_test.c src/provider.c src/project_state.c src/workflow.c src/reasoning.c src/model_capabilities.c src/cost.c src/oauth.c src/sha256.c -o /tmp/vibesolaris-claude-provider-test
	/tmp/vibesolaris-claude-provider-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/claude_config_test.c src/config.c src/config_stubs.c src/settings.c src/utf8.c src/oauth.c src/sha256.c -o /tmp/vibesolaris-claude-config-test
	/tmp/vibesolaris-claude-config-test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/custom_anthropic_agent_test.c src/provider.c $(AGENT_SRCS) $(AGENT_MCP_STUB) src/cost.c src/model_capabilities.c src/oauth.c src/sha256.c $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-custom-anthropic-agent-test
	/tmp/vibesolaris-custom-anthropic-agent-test

test-provider-cache:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/provider_cache_test.c src/provider.c $(AGENT_SRCS) $(AGENT_MCP_STUB) src/cost.c src/model_capabilities.c src/oauth.c src/sha256.c $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-provider-cache-test
	/tmp/vibesolaris-provider-cache-test

test-provider-body-json:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/provider_body_json_test.c src/provider.c $(AGENT_SRCS) $(AGENT_MCP_STUB) src/cost.c src/model_capabilities.c src/oauth.c src/sha256.c $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-provider-body-json-test
	/tmp/vibesolaris-provider-body-json-test

# Synthetic streaming benchmark; opt-in only, never part of `make test`.
bench-stream:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/stream_benchmark.c src/provider.c $(AGENT_SRCS) $(AGENT_MCP_STUB) src/tui_stream.c src/oauth.c src/sha256.c $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-stream-bench
	/tmp/vibesolaris-stream-bench

test-provider-stream:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/provider_stream_sse_test.c src/provider.c src/project_state.c src/workflow.c src/reasoning.c src/model_capabilities.c src/cost.c src/oauth.c src/sha256.c -o /tmp/vibesolaris-provider-stream-sse-test
	/tmp/vibesolaris-provider-stream-sse-test

test-provider-malformed:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/provider_malformed_response_test.c src/provider.c src/project_state.c src/workflow.c src/reasoning.c src/cost.c src/model_capabilities.c src/oauth.c src/sha256.c -o /tmp/vibesolaris-provider-malformed-test
	/tmp/vibesolaris-provider-malformed-test

test-trace-concurrency:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/trace_concurrency_test.c src/mcp.c -o /tmp/vibesolaris-trace-concurrency-test $(THREAD_LIBS)
	/tmp/vibesolaris-trace-concurrency-test

test-utf8-sanitize:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/utf8_sanitize_test.c src/utf8.c -o /tmp/vibesolaris-utf8-sanitize-test $(THREAD_LIBS)
	/tmp/vibesolaris-utf8-sanitize-test

test-agent-provider-error:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_provider_error_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-provider-error-test
	/tmp/vibesolaris-agent-provider-error-test

test-agent-script-directive:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_script_directive_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-script-directive-test
	/tmp/vibesolaris-agent-script-directive-test

test-agent-steering:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_steering_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-steering-test
	/tmp/vibesolaris-agent-steering-test

test-agent-gate-repair:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_gate_repair_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-gate-repair-test
	/tmp/vibesolaris-agent-gate-repair-test

test-project-md:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/project_md_test.c src/project_md.c -o /tmp/vibesolaris-project-md-test $(THREAD_LIBS)
	/tmp/vibesolaris-project-md-test

# Same test under ASan+UBSan: racy frees/overflows become hard failures.
test-trace-concurrency-asan:
	$(CC) $(CPPFLAGS) $(CFLAGS) -fsanitize=address,undefined -g -O1 tests/trace_concurrency_test.c src/mcp.c -o /tmp/vibesolaris-trace-concurrency-asan-test $(THREAD_LIBS)
	ASAN_OPTIONS=detect_leaks=0 /tmp/vibesolaris-trace-concurrency-asan-test

test-tui-stream:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_stream_test.c src/tui_stream.c -o /tmp/vibesolaris-tui-stream-test
	/tmp/vibesolaris-tui-stream-test

test-stream-sanitize:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/stream_sanitize_test.c src/stream_sanitize.c -o /tmp/vibesolaris-stream-sanitize-test
	/tmp/vibesolaris-stream-sanitize-test

test-gui-scroll:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/gui_scroll_test.c src/gui_scroll.c -o /tmp/vibesolaris-gui-scroll-test
	/tmp/vibesolaris-gui-scroll-test

test-gui-layout:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/gui_layout_test.c src/gui_layout.c -o /tmp/vibesolaris-gui-layout-test
	/tmp/vibesolaris-gui-layout-test

# Headless regressions for the actual GUI helpers; no running X server needed.
.PHONY: test-gui-integrations test-gui-render test-gui-headless
test-gui-integrations:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(X11_CFLAGS) tests/gui_integrations_test.c -o /tmp/vibesolaris-gui-integrations-test
	/tmp/vibesolaris-gui-integrations-test

test-gui-render:
	python3 tests/gui_attachments_test.py
	python3 tests/gui_message_rows_test.py
	python3 tests/gui_input_test.py
	python3 tests/gui_auth_test.py
	python3 tests/gui_response_test.py
	python3 tests/gui_paste_test.py
	python3 tests/gui_redraw_test.py

test-gui-headless: test-gui-layout test-gui-scroll test-gui-integrations test-gui-render

test-todo:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/todo_test.c src/todo.c -o /tmp/vibesolaris-todo-test
	/tmp/vibesolaris-todo-test

test-edit:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/edit_test.c src/edit.c -o /tmp/vibesolaris-edit-test
	/tmp/vibesolaris-edit-test

test-memory:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/memory_test.c src/memory.c -o /tmp/vibesolaris-memory-test
	/tmp/vibesolaris-memory-test

test-skill:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/skill_test.c src/skill.c -o /tmp/vibesolaris-skill-test
	/tmp/vibesolaris-skill-test

test-mcp-junie:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/mcp_junie_import_test.c src/mcp.c $(THREAD_LIBS) -o /tmp/vibesolaris-mcp-junie-test
	/tmp/vibesolaris-mcp-junie-test

test-coordinator:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/coordinator_test.c src/coordinator.c $(THREAD_LIBS) -o /tmp/vibesolaris-coordinator-test
	/tmp/vibesolaris-coordinator-test

test-tool-executor:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tool_executor_test.c src/tool_executor.c $(THREAD_LIBS) -o /tmp/vibesolaris-tool-executor-test
	/tmp/vibesolaris-tool-executor-test

test-glob:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/glob_test.c src/glob.c -o /tmp/vibesolaris-glob-test
	/tmp/vibesolaris-glob-test

test-grep:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/grep_test.c src/grep.c -o /tmp/vibesolaris-grep-test
	/tmp/vibesolaris-grep-test

test-notebook:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/notebook_test.c src/notebook.c -o /tmp/vibesolaris-notebook-test
	/tmp/vibesolaris-notebook-test

test-monitor:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/monitor_test.c src/monitor.c -o /tmp/vibesolaris-monitor-test
	/tmp/vibesolaris-monitor-test

test-multi-edit:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/multi_edit_test.c src/multi_edit.c -o /tmp/vibesolaris-multi-edit-test
	/tmp/vibesolaris-multi-edit-test

test-lsp:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/lsp_test.c src/lsp.c -o /tmp/vibesolaris-lsp-test
	/tmp/vibesolaris-lsp-test

test-permission:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/permission_test.c src/permission.c -o /tmp/vibesolaris-permission-test
	/tmp/vibesolaris-permission-test

test-markdown:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/markdown_test.c src/markdown.c -o /tmp/vibesolaris-markdown-test
	/tmp/vibesolaris-markdown-test

test-task:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/task_test.c src/task.c -o /tmp/vibesolaris-task-test
	/tmp/vibesolaris-task-test

test-checkpoint:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/checkpoint_test.c src/checkpoint.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-checkpoint-test
	/tmp/vibesolaris-checkpoint-test

test-dream:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/dream_test.c src/memory.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-dream-test
	/tmp/vibesolaris-dream-test

test-auto-mode:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/auto_mode_test.c src/auto_mode.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-auto-mode-test
	/tmp/vibesolaris-auto-mode-test

test-agent-team:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_team_test.c src/agent_team.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-agent-team-test
	/tmp/vibesolaris-agent-team-test

test-plugin:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/plugin_test.c src/plugin.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-plugin-test
	/tmp/vibesolaris-plugin-test

test-code-review:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/code_review_test.c src/code_review.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-code-review-test
	/tmp/vibesolaris-code-review-test

test-init-cmd:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/init_cmd_test.c src/init_cmd.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-init-cmd-test
	/tmp/vibesolaris-init-cmd-test

test-keybindings:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/keybindings_test.c src/keybindings.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-keybindings-test
	@d=$$(mktemp -d /tmp/vs-keybindings.XXXXXX) || exit 1; trap 'rm -rf "$$d"' 0 1 2 3 15; mkdir "$$d/.vibesolaris" || exit 1; HOME="$$d" /tmp/vibesolaris-keybindings-test

test-computer-use:
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHAVE_WAYLAND -DHAVE_COCOA tests/computer_use_backend_test.c src/computer_use.c src/computer_use_wayland.c src/computer_use_cocoa.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-computer-use-test
	/tmp/vibesolaris-computer-use-test

# Non-interactive Computer Use checks (detection, NULL-safety, headless
# degradation).  Safe for CI and SSH sessions: no input injection, no
# screen capture.
test-computer-use-macos:
	$(CC) $(CPPFLAGS) $(CFLAGS) -DHAVE_WAYLAND -DHAVE_COCOA tests/computer_use_macos_test.c src/computer_use.c src/computer_use_wayland.c src/computer_use_cocoa.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-computer-use-macos-test
	/tmp/vibesolaris-computer-use-macos-test

# GUI smoke test: the full GUI binary must link and must refuse a headless
# session cleanly instead of crashing.  Requires X11 development libraries
# to build, so it is not part of "make test".
test-gui: vibesolaris-gui
	@d=$$(mktemp -d /tmp/vs-gui.XXXXXX) || exit 1; trap 'rm -rf "$$d"' 0 1 2 3 15; \
	out=$$(unset DISPLAY WAYLAND_DISPLAY; HOME="$$d" ./vibesolaris-gui 2>&1); rc=$$?; \
	echo "$$out"; \
	if [ $$rc -eq 1 ] && echo "$$out" | grep -q "cannot open X display"; then \
		echo "ok: GUI refuses a headless session cleanly"; \
	else \
		echo "FAIL: GUI did not refuse a headless session cleanly (rc=$$rc)"; exit 1; \
	fi

test-goal: $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/goal_test.c $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-goal-test
	@d=$$(mktemp -d /tmp/vs-goal.XXXXXX) || exit 1; trap 'rm -rf "$$d"' 0 1 2 3 15; HOME="$$d" /tmp/vibesolaris-goal-test

# Full shared GUI/TUI initialization and persistence, with no real user config.
.PHONY: test-shared-settings
test-shared-settings: $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/shared_settings_test.c $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-shared-settings-test
	python3 tests/shared_settings_test.py
	@d=$$(mktemp -d /tmp/vs-shared-settings.XXXXXX) || exit 1; trap 'rm -rf "$$d"' 0 1 2 3 15; HOME="$$d" VIBESOLARIS_GLOBAL_CONFIG_DIR="$$d/shared" VIBESOLARIS_AUTO_DREAM=0 /tmp/vibesolaris-shared-settings-test

test-settings:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/settings_test.c src/settings.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-settings-test
	/tmp/vibesolaris-settings-test

test-hooks-extended:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/hooks_extended_test.c src/hooks.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-hooks-extended-test
	/tmp/vibesolaris-hooks-extended-test

test-project-index:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/project_index_test.c src/project_index.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-project-index-test
	/tmp/vibesolaris-project-index-test

test-tui-theme:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_theme_test.c src/tui_theme.c -o /tmp/vibesolaris-tui-theme-test
	/tmp/vibesolaris-tui-theme-test

test-tui-suggestions:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_suggestions_test.c src/tui_suggestions.c -o /tmp/vibesolaris-tui-suggestions-test
	/tmp/vibesolaris-tui-suggestions-test

test-tui-slash:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_slash_test.c src/tui_suggestions.c -o /tmp/vibesolaris-tui-slash-test
	/tmp/vibesolaris-tui-slash-test

test-tui-attachment-paste:
	CC="$(CC)" python3 tests/tui_attachment_paste_test.py

test-tui-editor: test-tui-attachment-paste
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_editor_test.c src/tui_editor.c -o /tmp/vibesolaris-tui-editor-test
	/tmp/vibesolaris-tui-editor-test

test-tui-choose: vibesolaris
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/tui_choose_mouse_test.c $(CORE) src/computer_use_stub.o src/computer_use_wayland.o src/computer_use_cocoa.o src/tui_stream.o src/tui_compositor.o -o /tmp/vibesolaris-tui-choose-test $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS)
	/tmp/vibesolaris-tui-choose-test

test-reasoning:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/reasoning_test.c src/reasoning.c -o /tmp/vibesolaris-reasoning-test
	/tmp/vibesolaris-reasoning-test

# Focused unit tests for cost, token budgeting, model capabilities, retries,
# protocol construction, and asynchronous tool scaffolding.
test-cost:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/cost_test.c src/cost.c -o /tmp/vibesolaris-cost-test
	/tmp/vibesolaris-cost-test

test-token-budget:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/token_budget_test.c src/token_budget.c -o /tmp/vibesolaris-token-budget-test
	/tmp/vibesolaris-token-budget-test

test-model-capabilities:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/model_capabilities_test.c src/model_capabilities.c -o /tmp/vibesolaris-model-capabilities-test
	/tmp/vibesolaris-model-capabilities-test

test-retry:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/retry_test.c src/retry.c -o /tmp/vibesolaris-retry-test
	/tmp/vibesolaris-retry-test

test-protocol:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/protocol_test.c src/protocol.c src/model_capabilities.c -o /tmp/vibesolaris-protocol-test
	/tmp/vibesolaris-protocol-test

test-async-tools:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/async_tools_test.c src/async_tools.c $(THREAD_LIBS) -o /tmp/vibesolaris-async-tools-test
	/tmp/vibesolaris-async-tools-test

test-rewind:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/rewind_test.c src/rewind.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-rewind-test
	/tmp/vibesolaris-rewind-test

test-security-review:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/security_review_test.c src/code_review.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-security-review-test
	/tmp/vibesolaris-security-review-test

test-loop:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/loop_test.c src/loop.c $(AGENT_MCP_STUB) $(THREAD_LIBS) -o /tmp/vibesolaris-loop-test
	/tmp/vibesolaris-loop-test

test-workflow-engine:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/workflow_engine_test.c src/workflow_engine.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-workflow-engine-test
	/tmp/vibesolaris-workflow-engine-test

test-cross-session:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/cross_session_test.c src/cross_session.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-cross-session-test
	/tmp/vibesolaris-cross-session-test

test-phase9:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/phase9_test.c src/phase9.c src/hooks.c $(AGENT_MCP_STUB) -o /tmp/vibesolaris-phase9-test
	/tmp/vibesolaris-phase9-test

# No X11, libcurl or libcrypto link dependencies.
test-basic: test-keybindings test-provider-stream test-tui-stream test-stream-sanitize test-gui-scroll test-gui-layout test-todo test-edit test-memory test-skill test-mcp-junie test-coordinator test-tool-executor test-glob test-grep test-notebook test-monitor test-multi-edit test-lsp test-permission test-markdown test-task test-checkpoint test-dream test-auto-mode test-agent-team test-plugin test-code-review test-init-cmd test-settings test-hooks-extended test-project-index test-tui-theme test-tui-suggestions test-tui-slash test-tui-editor test-tui-choose test-reasoning test-cost test-token-budget test-model-capabilities test-retry test-protocol test-async-tools test-rewind test-security-review test-loop test-workflow-engine test-cross-session test-phase9 test-computer-use-macos test-project-state test-conversation test-trace-concurrency test-utf8-sanitize

# No X11, but these targets link libcurl and libcrypto.
test-headless-deps: test-goal test-agent test-agent-extended-tools test-agent-plan-deferral test-agent-auto-plan-rearm test-subagent test-workflow test-claude-oauth test-provider-cache test-provider-malformed test-provider-body-json test-agent-provider-error test-agent-gate-repair test-project-md test-agent-script-directive test-agent-steering

test-headless: test-basic test-headless-deps

# Backend test may interact with the desktop; opt in explicitly.
test-optional: test-computer-use

test: test-headless

test-agent-auto-plan-rearm:
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/agent_auto_plan_rearm_test.c $(AGENT_SRCS) $(AGENT_MCP_STUB) $(CURL_LIBS) $(CRYPTO_LIBS) $(THREAD_LIBS) -o /tmp/vibesolaris-agent-auto-plan-rearm-test
	/tmp/vibesolaris-agent-auto-plan-rearm-test
