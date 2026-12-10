// Midway's cooperative process system on host fibers.
//
// MKT runs its game objects as "processes" (struct of 0x1140 bytes: header, a context block at
// +8, and its own MIPS stack). Four hand-written routines switch between them by saving and
// loading ra/sp/fp/gp/s0-s7 in a context block and "returning" through the loaded $ra:
//   0x80080964 save(block)          store the registers into block
//   0x8008099C restore(block)       load block and continue there (current context dropped)
//   0x800809F8 swap(to, from)       save into `from`, then restore `to`
//   0x80080A84 exec(block)          sp = fp = block.sp, gp = block.gp, jump to block.ra (new routine)
// Block layout: +0 ra, +4 sp, +8 fp, +0xC gp, +0x10..+0x2C s0-s7.
// The scheduler (func_8005A758) swaps from its own block (0x8014C338) to each process;
// a process sleeps (func_8005A88C) by swapping back, and kills itself (func_8005A69C) by restoring
// the scheduler's block.
//
// Statically recompiled code cannot return into another C stack, so every context is a fiber
// with its own recomp_context. A block remembers the ra/sp it was left with; when something
// switches to it and the block still holds them, its fiber resumes. If the game rewrote the block
// in the meantime (a new process, or a sleeping process given new code), a fresh fiber starts at
// the block's ra on the block's stack, and the old fiber is deleted.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <Windows.h>

#include "recomp.h"

namespace {
    struct Context {
        LPVOID fiber = nullptr;
        recomp_context* ctx = nullptr;   // registers of this context (owned unless base)
        bool base = false;                // the game thread itself (converted to a fiber)
        uint32_t resume_ra = 0;           // what the block held when this context switched away
        uint32_t resume_sp = 0;
        uint32_t block = 0;
    };

    struct Start {
        uint8_t* rdram;
        Context* context;
    };

    // Per game thread (only the main game thread runs processes, but keep it general).
    thread_local std::unordered_map<uint32_t, Context*> by_block;
    thread_local Context* current = nullptr;
    thread_local Context base_context;
    thread_local std::vector<Context*> to_delete;

    const bool trace = std::getenv("MKT_TRACE_PROCS") != nullptr;

    uint32_t rd(uint8_t* rdram, uint32_t addr) { return (uint32_t)MEM_W(0, (gpr)(int32_t)addr); }
    void wr(uint8_t* rdram, uint32_t addr, uint32_t v) { MEM_W(0, (gpr)(int32_t)addr) = (int32_t)v; }

    void copy_context(recomp_context* dst, const recomp_context* src) {
        std::memcpy(dst, src, sizeof(recomp_context));
        dst->f_odd = (src->f_odd == &src->f1.u32l) ? &dst->f1.u32l : &dst->f0.u32h;
    }

    // The base context: the game thread converted to a fiber, using the thread's own registers.
    Context* ensure_base(recomp_context* ctx) {
        if (current == nullptr) {
            base_context.fiber = ConvertThreadToFiber(nullptr);
            if (base_context.fiber == nullptr) {
                base_context.fiber = GetCurrentFiber();
            }
            base_context.ctx = ctx;
            base_context.base = true;
            current = &base_context;
        }
        return current;
    }

    void delete_pending() {
        for (size_t i = 0; i < to_delete.size();) {
            Context* c = to_delete[i];
            if (c == current) { ++i; continue; }
            DeleteFiber(c->fiber);
            delete c->ctx;
            delete c;
            to_delete.erase(to_delete.begin() + (ptrdiff_t)i);
        }
    }

    // Store the registers into the block, as the MIPS routine does, and bind the block to `c`.
    void save_block(uint8_t* rdram, recomp_context* ctx, uint32_t block, Context* c) {
        wr(rdram, block + 0x00, (uint32_t)ctx->r31);
        wr(rdram, block + 0x04, (uint32_t)ctx->r29);
        wr(rdram, block + 0x08, (uint32_t)ctx->r30);
        wr(rdram, block + 0x0C, (uint32_t)ctx->r28);
        const gpr s[8] = { ctx->r16, ctx->r17, ctx->r18, ctx->r19, ctx->r20, ctx->r21, ctx->r22, ctx->r23 };
        for (int i = 0; i < 8; i++) wr(rdram, block + 0x10 + 4 * i, (uint32_t)s[i]);
        c->resume_ra = (uint32_t)ctx->r31;
        c->resume_sp = (uint32_t)ctx->r29;
        auto it = by_block.find(block);
        if (it != by_block.end() && it->second != c) {
            it->second->block = 0;   // the old context no longer owns this block
        }
        if (c->block != 0 && c->block != block) {
            by_block.erase(c->block);
        }
        by_block[block] = c;
        c->block = block;
    }

    void __stdcall fiber_main(LPVOID param) {
        Start* s = static_cast<Start*>(param);
        uint8_t* rdram = s->rdram;
        Context* me = s->context;
        delete s;
        current = me;
        delete_pending();
        recomp_context* ctx = me->ctx;
        // jr $ra with ra = the routine: when it returns, $ra is still the routine (hardware loops).
        while (true) {
            recomp_func_t* f = LOOKUP_FUNC((int32_t)ctx->r31);
            f(rdram, ctx);
        }
    }

    // A new fiber running block's ra with the block's registers (inherits FPU mode etc. from `like`).
    Context* start_block(uint8_t* rdram, uint32_t block, const recomp_context* like, bool exec) {
        Context* c = new Context();
        c->ctx = new recomp_context();
        copy_context(c->ctx, like);
        recomp_context* ctx = c->ctx;
        uint32_t ra = rd(rdram, block + 0x00);
        uint32_t sp = rd(rdram, block + 0x04);
        ctx->r31 = (gpr)(int32_t)ra;
        ctx->r29 = (gpr)(int32_t)sp;
        ctx->r30 = (gpr)(int32_t)(exec ? sp : rd(rdram, block + 0x08));
        ctx->r28 = (gpr)(int32_t)rd(rdram, block + 0x0C);
        gpr* s[8] = { &ctx->r16, &ctx->r17, &ctx->r18, &ctx->r19, &ctx->r20, &ctx->r21, &ctx->r22, &ctx->r23 };
        if (!exec) {
            for (int i = 0; i < 8; i++) *s[i] = (gpr)(int32_t)rd(rdram, block + 0x10 + 4 * i);
        }
        ctx->r4 = (gpr)(int32_t)block;   // restore/exec leave a0 = the block
        c->fiber = CreateFiber(256 * 1024, fiber_main, new Start{ rdram, c });
        if (c->fiber == nullptr) {
            std::fprintf(stderr, "[procs] CreateFiber failed (%lu)\n", GetLastError());
            std::exit(EXIT_FAILURE);
        }
        auto it = by_block.find(block);
        if (it != by_block.end() && it->second != c) {
            Context* old = it->second;
            old->block = 0;
            if (!old->base && old != current) to_delete.push_back(old);   // exec drops `current` itself
        }
        by_block[block] = c;
        c->block = block;
        if (trace) std::printf("[procs] start block 0x%08X at 0x%08X sp 0x%08X%s\n", block, ra, sp, exec ? " (exec)" : "");
        return c;
    }

    // The context to run for `block`: its fiber if the block is as that context left it,
    // otherwise a fresh fiber at the block's ra.
    Context* target_for(uint8_t* rdram, uint32_t block, const recomp_context* like) {
        auto it = by_block.find(block);
        if (it != by_block.end()) {
            Context* c = it->second;
            if (rd(rdram, block) == c->resume_ra && rd(rdram, block + 4) == c->resume_sp) {
                return c;
            }
        }
        return start_block(rdram, block, like, false);
    }

    void switch_to(Context* to) {
        if (to == current) return;
        current = to;
        SwitchToFiber(to->fiber);
        // Back in this context (whoever switched here set `current` to us).
        delete_pending();
    }
}

extern "C" void mkt_proc_save(uint8_t* rdram, recomp_context* ctx) {
    Context* me = ensure_base(ctx);
    save_block(rdram, ctx, (uint32_t)ctx->r4, me);
}

extern "C" void mkt_proc_swap(uint8_t* rdram, recomp_context* ctx) {
    Context* me = ensure_base(ctx);
    uint32_t to = (uint32_t)ctx->r4, from = (uint32_t)ctx->r5;
    save_block(rdram, ctx, from, me);
    Context* target = target_for(rdram, to, ctx);
    switch_to(target);
}

extern "C" void mkt_proc_restore(uint8_t* rdram, recomp_context* ctx) {
    Context* me = ensure_base(ctx);
    uint32_t to = (uint32_t)ctx->r4;
    Context* target = target_for(rdram, to, ctx);
    if (target == me) {
        return;
    }
    // This context is dropped (a process ending itself).
    if (!me->base) {
        if (me->block != 0) { by_block.erase(me->block); me->block = 0; }
        to_delete.push_back(me);
    }
    switch_to(target);
    // Only the base context can come back here.
}

extern "C" void mkt_proc_exec(uint8_t* rdram, recomp_context* ctx) {
    Context* me = ensure_base(ctx);
    uint32_t block = (uint32_t)ctx->r4;
    Context* fresh = start_block(rdram, block, ctx, true);
    if (!me->base) {
        if (me->block != 0 && me->block != block) by_block.erase(me->block);
        me->block = 0;
        to_delete.push_back(me);
    }
    switch_to(fresh);
}
