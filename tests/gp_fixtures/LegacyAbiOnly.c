/* Version-guard-only fixture. This is NOT the historical GP implementation and
 * cannot provide model, temperature, F/G, or lifecycle behavior. */
__declspec(dllexport) unsigned gp_abi_version(void) { return 0x00010000; }
