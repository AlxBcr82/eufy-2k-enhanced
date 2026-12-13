/* Private continuation hook; native FP and SP remain the original worker's. */
.abicalls
.option pic2
.set noreorder
.text
.align 2
.globl home_sender_owned_entry
.hidden home_sender_owned_step
.ent home_sender_owned_entry
home_sender_owned_entry:
 addiu $sp,$sp,-32
 sw $ra,28($sp)
 sw $gp,24($sp)
 sw $fp,20($sp)
 addiu $t9,$t9,%lo(.Lowned_gp-home_sender_owned_entry)
.Lowned_gp:
 .cpload $t9
 /* setpriority(PRIO_PROCESS, this thread, -15): at nice 0 a key frame took 170-450 ms to send.
  * Once per worker: its frame is the key, refreshed every 256 packets in case a new worker
  * reuses the address. */
 lw $t0,%got(home_sender_priority_state)($gp)
 addiu $t0,$t0,%lo(home_sender_priority_state)
 lw $t1,0($t0)
 lw $t2,4($t0)
 addiu $t2,$t2,1
 sw $t2,4($t0)
 bne $t1,$fp,.Lraise
 andi $t2,$t2,255
 bnez $t2,.Lraised
 nop
.Lraise:
 sw $fp,0($t0)
 li $v0,4097
 move $a0,$zero
 move $a1,$zero
 li $a2,-15
 syscall
.Lraised:
 lw $t9,%call16(home_sender_owned_step)($gp)
 jalr $t9
 move $a0,$fp
 lw $fp,20($sp)
 lw $gp,24($sp)
 lw $ra,28($sp)
 addiu $sp,$sp,32
 jr $v0
 nop
.end home_sender_owned_entry
.local home_sender_priority_state
.comm home_sender_priority_state,8,4
.section .note.GNU-stack,"",@progbits
