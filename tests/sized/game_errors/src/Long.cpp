// A source of the fixture project with a function over the limit and no allowance: an error, exit code 1.
namespace game
{

int Long()
{
    int a{1};
    int z{0};
    int b{2};
    int c{3};
    int d{4};
    return a + b + c + d;
}

}  // namespace game
