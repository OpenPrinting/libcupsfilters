int test_pclmtoraster_stream_errors(void);
int test_pclmtoraster_colorspace(void);

int
main(void)
{
  int status = 0;

  status |= test_pclmtoraster_stream_errors();
  status |= test_pclmtoraster_colorspace();

  return (status);
}
