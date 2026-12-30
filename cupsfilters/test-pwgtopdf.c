int test_pwgtopdf_srgb(void);
int test_pwgtopdf_icc(void);

int
main(void)
{
  int status = 0;

  status |= test_pwgtopdf_srgb();
  status |= test_pwgtopdf_icc();

  return (status);
}
