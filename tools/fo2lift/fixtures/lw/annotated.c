/* synthetic */
void sub_00401000(void) {
  fp_push(_st[0]);
  RECOMP_CALL(sub_00401100);
  fp_pop();
  RECOMP_RETURN();
}
void sub_00401100(void) {
  RECOMP_CALL(sub_00401000);
  fp_push(_st[0]); /* RECOMP_UNIMPL in a comment */
  RECOMP_RETURN();
}
void sub_00401200(void) {
  fp_push(_st[0]);
  if (a) goto L_00401210;
  fp_push(_st[1]);
L_00401210: fp_pop();
  RECOMP_RETURN();
}
void sub_00401300(void) {
  fp_push(_st[0]);
  RECOMP_CALL(sub_00401900);
  fp_pop(); fp_pop();
  RECOMP_CALL(sub_00401900);
  fp_pop();
  RECOMP_RETURN();
}
void sub_00401400(void) {
  RECOMP_ICALL_LW(1, f);
  fp_pop();
  RECOMP_ICALL_LW(1, g);
  fp_push(_st[0]);
  RECOMP_RETURN();
}
void sub_00401500(void) {
  fp_push(_st[0]);
  RECOMP_ITAIL(0x00401000u);
}
void sub_00401600(void) {
  fp_push(_st[0]);
  CPUID();
  RECOMP_ITAIL(dyn);
}
void sub_00401700(void) {
  fp_push(_st[0]);
  goto L_00401999;
  RECOMP_RETURN();
}
void sub_00401800(void) {
  fp_push(1.0);
  RECOMP_CALL_LW(0, sub_00401900);
  RECOMP_CALL_LW(1, sub_00401900);
  fp_pop();
  RECOMP_RETURN();
}
